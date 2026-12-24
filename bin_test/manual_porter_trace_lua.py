#!/usr/bin/env python3
"""porter_trace.lua の表示を、porter_trace_format.py と porter_trace.py の出力と突き合わせる。

tshark 4.4 以降が必要なため、make bin-test と CI の対象にしない (名前を test_ で始めない)。
解析器または記録の形式を変えたときに、手元で実行する。

    python3 app/porter/bin_test/manual_porter_trace_lua.py [--tshark <tshark のパス>] [記録ファイル ...]

記録ファイルを指定しない場合は、テストの中で組み立てた記録と、data/ のサンプルを使う。
終了コードは、0 が一致、1 が不一致、2 が tshark を使えない場合。詳細は docs/trace-file-format.md を参照する。
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Optional, Sequence

# 埋め込み版 Python (._pth) はスクリプトのディレクトリを sys.path に入れないため、明示的に追加する。
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
# 試験対象の bin/ を明示的に追加する。PYTHONPATH には依存しない。
BIN_DIRECTORY = Path(__file__).resolve().parent.parent / "bin"
sys.path.insert(0, str(BIN_DIRECTORY))

import porter_trace as tool  # noqa: E402
import porter_trace_format as trace_format  # noqa: E402
import test_porter_trace as samples  # noqa: E402

DISSECTOR = BIN_DIRECTORY / "porter_trace.lua"
MINIMUM_VERSION = (4, 4)
EXIT_MATCHED = 0
EXIT_DIFFERENT = 1
EXIT_UNAVAILABLE = 2
PREFIX = "porter_trace."
HEADER_NAMES = tuple(
    dict.fromkeys(name for table in (trace_format.PACKET_FIELDS, trace_format.SUMMARY_FIELDS) for name, *_ in table)
)
SEPARATOR = "\x1f"  # 1 つの記録に複数ある値の区切り。値には現れない文字を使う。


def build_samples() -> dict[str, bytes]:
    """境界の値と、分割、圧縮、順序の入れ替わり、読めない本文を含む記録ファイルを作る。"""
    text = "圧縮したメッセージ ".encode("utf-8") * 300
    packed = samples.compress(text)
    element, packet = samples.element, samples.packet
    more, compressed, continuation = samples.MORE, samples.COMPRESSED, samples.CONTINUATION
    encrypted = samples.FLAG_DATA | samples.FLAG_ENCRYPTED
    fields = [
        packet(
            0xFFFFFFFF, element(b"max"), direction=samples.RECV, service_type=service_type, path=7, valid=0x003F,
            flags=0x1021, marks=3, port=65535, address=b"\xff\xfe\xfd\xfc", service_id=-(2**63), session=0xFFFFFFFF,
            member=0xFFFFFFFF,
        )
        for service_type in range(0, 13)
    ]  # fmt: skip
    fields += [packet(1, result=result, valid=0x0011, direction=samples.RECV) for result in range(0, 27)]
    fields += [packet(2, valid=1 << bit) for bit in range(6)]
    fields += [packet(3, header_length=104, valid=0x3F), packet(4, element(b"longer"), header_length=128)]
    fields += [packet(5, version=2), packet(6, header_length=100)]
    fields += [samples.summary(reason, 2**63 + reason, 2**64 - 1) for reason in range(0, 8)]
    messages = [
        packet(1, element(b"one") + element(b"") + element(b"AB", more)),
        packet(3, element(b"FG", continuation) + element(b"next")),
        packet(2, element(b"C", more | continuation) + element(b"DE", more | continuation)),
        packet(2, element(b"C", more | continuation) + element(b"DE", more | continuation), marks=1),
        packet(4, element(packed[:20], more | compressed)),
        packet(4, element(packed[:20], more | compressed), path=1),
        packet(5, element(packed[20:], continuation | compressed)),
        packet(6, element(samples.compress(b"z" * 65535), compressed)),
        packet(7, element(packed[:-3], compressed)),
        packet(8, element(b"lost", more)),
        packet(10, element(b"tail", continuation)),
        packet(11, body_size=100),
        packet(12, b"cipher", flags=encrypted),
        packet(13, element(b"plain"), flags=encrypted, marks=samples.PLAINTEXT),
        packet(14, element(b"whole") + element(b"cut-cut")[:9], body_size=24),
        packet(15, element(b"discarded"), direction=samples.RECV, result=20),
        packet(0xFFFFFFFF, element(b"wrap", more), session=9),
        packet(0, element(b"ped", continuation), session=9),
        packet(1, element(b"peer-a", more), service_type=8, port=1),
        packet(1, element(b"peer-b", more), service_type=8, port=2),
        packet(2, element(b"-end", continuation), service_type=8, port=1),
        packet(2, element(b"-fin", continuation), service_type=8, port=2),
    ]
    return {
        "generated-fields.pcapng": samples.section() + b"".join(fields),
        "generated-messages.pcapng": samples.section() + b"".join(messages),
    }


def run_tshark(tshark: str, arguments: Sequence[str], home: Path) -> str:
    """tshark を実行する。利用者の設定を読ませず、root の場合は一般ユーザーとして起動する。

    root で起動した tshark は、-X lua_script で指定した解析器を読み込まない。
    see: https://gitlab.com/wireshark/wireshark/-/raw/release-4.4/epan/wslua/init_wslua.c
    """
    environment = dict(os.environ, HOME=str(home), WIRESHARK_CONFIG_DIR=str(home))
    identity: dict[str, object] = {}
    if hasattr(os, "geteuid") and os.geteuid() == 0:
        identity = {"user": 65534, "group": 65534, "extra_groups": []}
    result = subprocess.run(
        [tshark, *arguments], capture_output=True, text=True, encoding="utf-8", env=environment, check=False, **identity
    )  # type: ignore[call-overload]
    if result.returncode != 0 or "Lua Error" in result.stdout + result.stderr:
        raise RuntimeError(f"tshark が失敗しました (終了コード {result.returncode}):\n{result.stderr}")
    return result.stdout


def unavailable_reason(tshark: Optional[str], home: Path) -> str:
    if tshark is None:
        return "tshark がありません"
    # 版の説明は途中で折り返されるため、改行を空白に置き換えてから探す。
    version_text = " ".join(run_tshark(tshark, ["-v"], home).split())
    match = re.search(r"(\d+)\.(\d+)\.\d+", version_text)
    if match is None or (int(match.group(1)), int(match.group(2))) < MINIMUM_VERSION:
        return f"tshark 4.4 以降が必要です: {version_text[:60]}"
    if "with Lua" not in version_text:
        return "この tshark は Lua の解析器を使えません"
    print(version_text[: version_text.find(". ") + 1] or version_text[:60])
    return ""


def dissected_rows(tshark: str, dissector: Path, path: Path, names: Sequence[str], home: Path) -> list[dict[str, str]]:
    arguments = ["-n", "-X", f"lua_script:{dissector}", "-r", str(path), "-T", "fields", "-E", "separator=/t"]
    arguments += ["-E", "occurrence=a", "-E", f"aggregator={SEPARATOR}"]
    for name in names:
        arguments += ["-e", name]
    lines = run_tshark(tshark, arguments, home).split("\n")[:-1]
    return [dict(zip(names, line.split("\t"))) for line in lines]


def expected_text(name: str, value: trace_format.FieldValue) -> str:
    if value is None:
        return ""
    return str(value) if name == "peer_ipv4" else str(int(value))


def actual_text(name: str, value: str) -> str:
    if value == "" or name == "peer_ipv4":
        return value
    return str(int(value, 0))


def compare_file(tshark: str, dissector: Path, path: Path, home: Path) -> list[str]:
    """1 つの記録ファイルの、記録ヘッダーの全項目と、組み立てたメッセージを突き合わせる。"""
    differences: list[str] = []
    statistics = trace_format.ReadStatistics(path)
    records = list(trace_format.read_records(path, statistics))
    names = ["frame.number", *(PREFIX + name for name in HEADER_NAMES), PREFIX + "message.data", PREFIX + "body"]
    rows = {int(row["frame.number"]): row for row in dissected_rows(tshark, dissector, path, names, home)}
    dissected = {frame for frame, row in rows.items() if row[PREFIX + "version"] != ""}
    if dissected != {record.frame for record in records}:
        differences.append(f"{path.name}: 表示した記録の番号が一致しません")
    for record in records:
        row = rows.get(record.frame)
        if row is None:
            continue
        for name in HEADER_NAMES:
            expected = expected_text(name, record.fields.get(name))
            actual = actual_text(name, row[PREFIX + name])
            if expected != actual:
                differences.append(f"{path.name} 記録 {record.frame} {name}: 期待 {expected!r}、表示 {actual!r}")
        if row[PREFIX + "body"] != record.body.hex():
            differences.append(f"{path.name} 記録 {record.frame} body: 保存した本文が一致しません")
    # 複数の経路へ送った同じメッセージを、解析器は経路ごとの記録に表示するため、内容の集合で比べる。
    expected_messages = {
        message.data.hex() for message in tool.iterate_messages(records) if message.reason == "" and message.data
    }
    actual_messages = {
        data for row in rows.values() for data in row[PREFIX + "message.data"].split(SEPARATOR) if data != ""
    }
    for data in sorted(expected_messages - actual_messages):
        differences.append(f"{path.name}: 解析器が表示しないメッセージ {data[:80]}")
    for data in sorted(actual_messages - expected_messages):
        differences.append(f"{path.name}: 解析器だけが表示するメッセージ {data[:80]}")
    print(f"{path.name}: 記録 {len(records)} 件、メッセージ {len(expected_messages)} 種類、不一致 {len(differences)} 件")
    return differences


def main(arguments: Sequence[str]) -> int:
    tool.configure_output_encoding()
    parser = argparse.ArgumentParser(description="porter_trace.lua の表示を porter_trace.py と突き合わせる。")
    parser.add_argument("--tshark", default=shutil.which("tshark"), help="tshark のパス (既定は PATH から探す)")
    parser.add_argument("paths", nargs="*", type=Path, metavar="FILE", help="記録ファイル")
    options = parser.parse_args(arguments)
    with tempfile.TemporaryDirectory() as directory_name:
        directory = Path(directory_name)
        directory.chmod(0o755)
        home = directory / "home"
        home.mkdir(mode=0o777)
        home.chmod(0o777)
        reason = unavailable_reason(options.tshark, home)
        if reason:
            print(reason, file=sys.stderr)
            return EXIT_UNAVAILABLE
        contents = {path.name: path.read_bytes() for path in options.paths}
        if not contents:
            contents = build_samples()
            contents.update({path.name: path.read_bytes() for path in sorted(samples.DATA_DIRECTORY.glob("*.pcapng"))})
        # 記録ファイルは所有者しか読めないため、一般ユーザーの tshark が読める複製を渡す。
        dissector = directory / DISSECTOR.name
        contents[dissector.name] = DISSECTOR.read_bytes()
        for name, content in contents.items():
            target = directory / name
            target.write_bytes(content)
            target.chmod(0o644)
        differences: list[str] = []
        for name in contents:
            if name != dissector.name:
                differences += compare_file(options.tshark, dissector, directory / name, home)
    for difference in differences:
        print(difference, file=sys.stderr)
    return EXIT_DIFFERENT if differences else EXIT_MATCHED


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
