#!/usr/bin/env python3
"""porter-test で決まった内容の通信を行い、通信記録のサンプルを data/ に作る。

test_porter_trace.py と manual_porter_trace_lua.py が読むサンプルを、Linux と Windows で同じ手順で作るために使う。
テストではないため、make bin-test では実行しない (名前を test_ で始めない)。記録の形式を変えたときに、両方の OS で実行する。

    python3 app/porter/bin_test/make_porter_trace_samples.py <porter-test のパス>

data/<OS>-sender.pcapng と data/<OS>-receiver.pcapng を作る。暗号化は使わず、鍵を扱わない。
通信は 127.0.0.1 の中だけで行い、送るデータは、このスクリプトが作る固定の内容だけである。
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Sequence

DATA_DIRECTORY = Path(__file__).resolve().parent / "data"
SERVICE_ID = 1001
TIMEOUT_SECONDS = 20
# 送る内容。1 件のテキスト、分割する 3,000 バイト、圧縮する 4,000 バイトの順に送る。
TEXT = "porter trace sample"
FRAGMENTED = bytes((index * 7 + index // 256) % 251 for index in range(3000))
COMPRESSED = b"porter trace sample, compressed. " * 121 + b"0123456"


class PorterTest:
    """porter-test を 1 つ起動し、標準入力から命令を送る。"""

    def __init__(self, executable: str, directory: Path) -> None:
        self.lines: list[str] = []
        # 受信したデータを porter-test が保存する一時ファイルも、作業ディレクトリと一緒に削除されるようにする。
        environment = dict(os.environ, TMP=str(directory), TEMP=str(directory), TMPDIR=str(directory))
        self.process = subprocess.Popen(
            [executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, encoding="utf-8", cwd=directory, env=environment,
        )  # fmt: skip
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self) -> None:
        assert self.process.stdout is not None
        for line in self.process.stdout:
            self.lines.append(line)

    def command(self, text: str) -> None:
        assert self.process.stdin is not None
        self.process.stdin.write(text + "\n")
        self.process.stdin.flush()

    def wait_for(self, text: str, count: int = 1) -> None:
        deadline = time.monotonic() + TIMEOUT_SECONDS
        while sum(text in line for line in list(self.lines)) < count:
            if time.monotonic() > deadline:
                raise RuntimeError(f"{text!r} が表示されませんでした:\n{''.join(self.lines)}")
            time.sleep(0.05)

    def finish(self) -> None:
        self.command("exit")
        self.process.wait(TIMEOUT_SECONDS)


def write_configuration(directory: Path, role: str) -> str:
    """片方向 unicast のサービスと、全文を記録するトレース設定を書く。"""
    output = directory / f"{role}-trace"
    output.mkdir()
    configuration = {
        "global": {"max_payload": 1376, "udp_health_interval": "500ms", "udp_health_timeout": "5000ms"},
        "services": {
            str(SERVICE_ID): {
                "type": "unicast", "src_addr1": "127.0.0.1", "dst_addr1": "127.0.0.1",
                "src_port": 59971, "dst_port": 59972,
            }
        },
    }  # fmt: skip
    trace = {str(SERVICE_ID): {"verbosity": "full", "output_dir": output.as_posix()}}
    (directory / f"{role}.json").write_text(json.dumps(configuration), encoding="utf-8")
    (directory / f"{role}.trace.jsonc").write_text(json.dumps(trace), encoding="utf-8")
    return f"{role}.json"


def exchange(executable: str, directory: Path) -> None:
    # 作業ディレクトリからの相対パスで指定し、一時ディレクトリのパスに空白があっても命令を分けないようにする。
    receiver, sender = PorterTest(executable, directory), PorterTest(executable, directory)
    try:
        for name, content in (("fragmented.bin", FRAGMENTED), ("compressed.bin", COMPRESSED)):
            (directory / name).write_bytes(content)
        receiver.command(f"open receiver {write_configuration(directory, 'receiver')} {SERVICE_ID}")
        receiver.wait_for("受信待機中")
        sender.command(f"open sender {write_configuration(directory, 'sender')} {SERVICE_ID}")
        sender.wait_for("送信準備完了")
        commands = (f"send {TEXT}", "file fragmented.bin", "file --compress compressed.bin")
        for number, command in enumerate(commands, start=1):
            sender.command(command)
            receiver.wait_for("] 受信 (", number)
        for process in (sender, receiver):
            process.command("close")
            process.wait_for("サービスを閉じました")
    finally:
        sender.finish()
        receiver.finish()


def main(arguments: Sequence[str]) -> int:
    if len(arguments) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    system = "windows" if sys.platform == "win32" else "linux"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory_name:
        directory = Path(directory_name)
        exchange(str(Path(arguments[0]).resolve()), directory)
        DATA_DIRECTORY.mkdir(exist_ok=True)
        for role in ("sender", "receiver"):
            (source,) = (directory / f"{role}-trace").glob("*.pcapng")
            target = DATA_DIRECTORY / f"{system}-{role}.pcapng"
            shutil.copyfile(source, target)
            print(f"{target.name}: {target.stat().st_size} byte")
    return 0


if __name__ == "__main__":
    for output_stream in (sys.stdout, sys.stderr):
        if hasattr(output_stream, "reconfigure"):
            output_stream.reconfigure(encoding="utf-8")
    sys.exit(main(sys.argv[1:]))
