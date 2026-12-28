#!/usr/bin/env python3
"""porter_trace.py と porter_trace_format.py の単体テスト。

記録ファイルは、形式の仕様 (docs/trace-file-format.md) に従ってテストの中で組み立てる。
data/ のサンプルは、porter が実際に書き出した記録ファイルである。
"""

from __future__ import annotations

import contextlib
import io
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from typing import Optional, Sequence

# 埋め込み版 Python (._pth) はスクリプトのディレクトリを sys.path に入れないため、明示的に追加する。
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
# 試験対象の bin/ を明示的に追加する。PYTHONPATH には依存しない。
BIN_DIRECTORY = Path(__file__).resolve().parent.parent / "bin"
sys.path.insert(0, str(BIN_DIRECTORY))

import make_porter_trace_samples as sample  # noqa: E402
import porter_trace as tool  # noqa: E402
import porter_trace_format as trace_format  # noqa: E402

DATA_DIRECTORY = Path(__file__).resolve().parent / "data"
SEND = trace_format.DIRECTION_SEND
RECV = trace_format.DIRECTION_RECV
RETRANSMIT = trace_format.RECORD_FLAG_RETRANSMIT
PLAINTEXT = trace_format.RECORD_FLAG_BODY_PLAINTEXT
ALL_VALID = 0x001F
FLAG_DATA = 0x0001
FLAG_PING = 0x0004
FLAG_FIN = 0x0010
FLAG_ENCRYPTED = 0x0020
MORE = 0x0001
COMPRESSED = 0x0002
CONTINUATION = 0x0004
BASE_TIME = 1766534400  # 2025-12-24T00:00:00Z


def section(link_type: int = 147, magic: int = 0x1A2B3C4D) -> bytes:
    """Section Header Block と Interface Description Block を作る。"""
    header = struct.pack("<IIIHHqI", 0x0A0D0D0A, 28, magic, 1, 0, -1, 28)
    option = struct.pack("<HHB3xHH", 9, 1, 9, 0, 0)
    return header + struct.pack("<IIHHI", 1, 32, link_type, 0, 0) + option + struct.pack("<I", 32)


def block(data: bytes) -> bytes:
    """Enhanced Packet Block を作る。"""
    padded = data + b"\0" * (-len(data) % 4)
    size = 32 + len(padded)
    return struct.pack("<IIIIIII", 6, size, 0, 0, 0, len(data), len(data)) + padded + struct.pack("<I", size)


def packet(
    seq: int = 0,
    body: bytes = b"",
    *,
    body_size: Optional[int] = None,
    direction: int = SEND,
    service_type: int = 4,
    path: int = 0,
    result: int = 0,
    marks: int = 0,
    valid: int = ALL_VALID,
    flags: int = FLAG_DATA,
    port: int = 5000,
    address: bytes = b"\x7f\0\0\1",
    service_id: int = 1001,
    session: int = 0x1A2B3C4D,
    member: int = 0,
    version: int = 1,
    header_length: int = 112,
    seconds: int = BASE_TIME,
) -> bytes:
    """パケットの記録 1 件のブロックを作る。"""
    original = len(body) if body_size is None else body_size
    header = struct.pack(
        "<BBHBBBBHHHH4sIIIqqqqqqqIIQII",
        version, 1, header_length, direction, service_type, path, result, marks, valid, flags, port, address,
        96 + original, original, len(body), service_id, seconds, 123456789, 50, 7, BASE_TIME - 10, 5, session,
        seq, 2**63 + seq, member, 3,
    )  # fmt: skip
    return block(header[:header_length].ljust(header_length, b"\xee") + body)


def summary(reason: int, dropped: int, discarded: int = 0, service_id: int = 1001) -> bytes:
    """集計の記録 1 件のブロックを作る。"""
    return block(
        struct.pack("<BBHB3xqqqqqQQ", 1, 2, 64, reason, service_id, BASE_TIME, 1, 60, 2, dropped, discarded)
    )


def element(data: bytes, flags: int = 0) -> bytes:
    return struct.pack(">HI", flags, len(data)) + data


def compress(data: bytes) -> bytes:
    compressor = zlib.compressobj(wbits=-15)
    return struct.pack(">Q", len(data)) + compressor.compress(data) + compressor.flush()


class TraceTestCase(unittest.TestCase):
    def setUp(self) -> None:
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)

    def write(self, content: bytes, name: str = "porter-trace-1001-20251224T000000Z-42-0001.pcapng") -> Path:
        path = self.directory / name
        path.write_bytes(content)
        return path

    def run_tool(self, *arguments: str) -> tuple[int, str, str]:
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            code = tool.run(tool.parse_arguments(arguments))
        return code, output.getvalue(), errors.getvalue()

    def show(self, path: Path) -> tuple[int, list[dict[str, object]], str]:
        code, output, errors = self.run_tool("show", "--format", "jsonl", str(path))
        return code, [json.loads(line) for line in output.splitlines()], errors

    def messages(self, blocks: Sequence[bytes]) -> list[dict[str, object]]:
        path = self.write(section() + b"".join(blocks))
        code, output, _ = self.run_tool("messages", "--format", "jsonl", str(path))
        self.assertEqual(0, code)
        return [json.loads(line) for line in output.splitlines()]


class ShowTest(TraceTestCase):
    def test_every_packet_field_is_read(self) -> None:
        path = self.write(
            section()
            + packet(
                seq=0xFFFFFFFF, body=b"abcde", body_size=1376, direction=RECV, service_type=11, path=7, result=0,
                marks=RETRANSMIT | PLAINTEXT, valid=0x003F, flags=0x1021, port=65535, address=b"\xc0\0\2\x01",
                service_id=-5, member=77,
            )
        )  # fmt: skip
        code, records, _ = self.show(path)
        self.assertEqual(0, code)
        expected = {
            "file": path.name, "frame": 1, "version": 1, "kind": 1, "header_length": 112, "direction": 2,
            "service_type": 11, "path_index": 7, "result": 0, "record_flags": 3, "valid_fields": 0x3F,
            "packet_flags": 0x1021, "peer_port": 65535, "peer_ipv4": "192.0.2.1", "wire_size": 1472,
            "body_size": 1376, "body_saved_size": 5, "service_id": -5, "utc_sec": BASE_TIME, "utc_nsec": 123456789,
            "monotonic_sec": 50, "monotonic_nsec": 7, "session_utc_sec": BASE_TIME - 10, "session_utc_nsec": 5,
            "session_id": 0x1A2B3C4D, "seq_num": 0xFFFFFFFF, "tx_counter": 2**63 + 0xFFFFFFFF, "member_id": 77,
            "tx_counter_high": 3,
        }  # fmt: skip
        self.assertEqual([expected], records)

    def test_summary_record_is_read(self) -> None:
        path = self.write(section() + summary(6, 12, 34))
        _, records, _ = self.show(path)
        self.assertEqual(
            [{
                "file": path.name, "frame": 1, "version": 1, "kind": 2, "header_length": 64, "reason": 6,
                "service_id": 1001, "utc_sec": BASE_TIME, "utc_nsec": 1, "monotonic_sec": 60, "monotonic_nsec": 2,
                "dropped_count": 12, "discarded_count": 34,
            }],
            records,
        )  # fmt: skip

    def test_invalid_fields_have_no_value(self) -> None:
        _, records, _ = self.show(self.write(section() + packet(valid=0, result=16)))
        names = {name for name, value in records[0].items() if value is None}
        self.assertEqual(
            {
                "packet_flags", "peer_port", "peer_ipv4", "session_utc_sec", "session_utc_nsec", "session_id",
                "seq_num", "tx_counter", "tx_counter_high", "member_id",
            },
            names,
        )  # fmt: skip

    def test_short_header_has_no_added_fields(self) -> None:
        _, records, _ = self.show(self.write(section() + packet(valid=0x3F, header_length=104, body=b"xy")))
        self.assertIsNone(records[0]["member_id"])
        self.assertIsNone(records[0]["tx_counter_high"])
        self.assertEqual(2**63, records[0]["tx_counter"])
        self.assertEqual(2, records[0]["body_saved_size"])

    def test_longer_header_is_skipped_to_body(self) -> None:
        # 将来の項目を末尾に加えた記録でも、長さの直後から本文を読む。
        messages = self.messages([packet(1, element(b"future"), header_length=120)])
        self.assertEqual([b"future".hex()], [message["data"] for message in messages])

    def test_text_shows_names(self) -> None:
        path = self.write(
            section()
            + packet(5, b"ab", body_size=9, marks=RETRANSMIT, flags=0x0021)
            + packet(valid=0, direction=RECV, result=19)
            + summary(3, 2)
        )
        _, output, _ = self.run_tool("show", str(path))
        lines = output.splitlines()
        self.assertEqual(
            "2025-12-24T00:00:00.123456789Z send service=1001 path=0 unicast peer=127.0.0.1:5000 DATA|ENCRYPTED "
            f"session=1a2b3c4d@2025-12-23T23:59:50.000000005Z seq=5 tx={(3 << 64) | (2**63 + 5)} wire=105 body=2/9 "
            "result=OK [RETRANSMIT]",
            lines[0],
        )
        self.assertEqual(
            "2025-12-24T00:00:00.123456789Z recv service=1001 path=0 unicast wire=96 body=0/0 result=AUTHENTICATION",
            lines[1],
        )
        self.assertEqual("2025-12-24T00:00:00.000000001Z 集計 service=1001 理由=STALLED 欠落した記録=2 捨てた記録=0", lines[2])

    def test_text_shows_low_disk_space(self) -> None:
        # 空き容量の不足による停止の理由 (7) を、番号でなく名前で表示する。
        path = self.write(section() + summary(7, 2, 3))
        _, records, _ = self.show(path)
        self.assertEqual([7], [record["reason"] for record in records])
        _, output, _ = self.run_tool("show", str(path))
        self.assertEqual(
            "2025-12-24T00:00:00.000000001Z 集計 service=1001 理由=LOW_DISK_SPACE 欠落した記録=2 捨てた記録=3\n", output
        )

    def test_summary_reason_names_match(self) -> None:
        # 集計の理由の番号と名前が、porter の定義、Python のスクリプト、Wireshark の解析器で一致する。
        root = BIN_DIRECTORY.parent
        header = root / "prod" / "include_internal" / "porter" / "trace" / "trace_format.h"
        defined = {
            int(number): name
            for name, number in re.findall(
                r"^\s*POTR_TRACE_SUMMARY_REASON_(\w+)\s*=\s*(\d+)", header.read_text(encoding="utf-8"), re.MULTILINE
            )
        }
        dissector = (BIN_DIRECTORY / "porter_trace.lua").read_text(encoding="utf-8")
        table = re.search(r"^local reason_names = \{(.*?)^\}", dissector, re.MULTILINE | re.DOTALL)
        assert table is not None
        shown = {int(number): name for number, name in re.findall(r'\[(\d+)\] = "(\w+)"', table.group(1))}
        self.assertEqual("LOW_DISK_SPACE", defined[7])
        self.assertEqual(defined, trace_format.SUMMARY_REASON_NAMES)
        self.assertEqual(defined, shown)

    def test_text_shows_group_key_acknowledgement(self) -> None:
        # グループ鍵の受け取りの返信と、閉塞による破棄を、番号でなく名前で表示する。
        path = self.write(section() + packet(direction=RECV, result=26, flags=0x2020))
        _, output, _ = self.run_tool("show", str(path))
        self.assertIn(" ENCRYPTED|KEY_ACK ", output)
        self.assertIn("result=BLOCKED", output)

    def test_unknown_values_are_shown_as_numbers(self) -> None:
        path = self.write(section() + packet(direction=9, service_type=99, result=200, marks=0x8000, flags=0x8001))
        _, output, _ = self.run_tool("show", str(path))
        for text in (" 9 service=", " 99 peer=", "DATA|0x8000", "result=200", "[0x8000]"):
            self.assertIn(text, output)

    def test_service_filter(self) -> None:
        path = self.write(section() + packet(1, service_id=1) + packet(2, service_id=2) + summary(5, 0, service_id=1))
        _, output, _ = self.run_tool("show", "--format", "jsonl", "--service", "1", str(path))
        self.assertEqual([1, 1], [json.loads(line)["service_id"] for line in output.splitlines()])

    def test_directory_is_read_in_generation_order(self) -> None:
        stem = "porter-trace-1001-20251224T000000Z-42"
        self.write(section() + packet(3), f"{stem}-10000.pcapng")
        self.write(section() + packet(2), f"{stem}-9999.pcapng")
        self.write(section() + packet(9), "unrelated.pcapng")
        _, records, _ = self.show(self.directory)
        self.assertEqual([2, 3], [record["seq_num"] for record in records])


class BrokenFileTest(TraceTestCase):
    def test_incomplete_tail_is_excluded_at_every_length(self) -> None:
        whole = packet(1, b"abc")
        for length in range(1, len(whole)):
            with self.subTest(length=length):
                path = self.write(section() + packet(0) + whole[:length])
                code, records, errors = self.show(path)
                self.assertEqual(0, code)
                self.assertEqual([0], [record["seq_num"] for record in records])
                self.assertIn(f"末尾の {length} バイト", errors)

    def test_invalid_length_in_the_middle_stops_with_error(self) -> None:
        good = packet(0)
        for size in (0, 8, 13, 32 * 1024 * 1024):
            with self.subTest(size=size):
                broken = struct.pack("<II", 6, size) + packet(1)[8:]
                path = self.write(section() + good + broken + packet(2))
                code, records, errors = self.show(path)
                self.assertEqual(3, code)
                self.assertEqual(1, len(records))
                self.assertIn(f"位置 {60 + len(good)}: ブロックの長さ {size} が不正", errors)

    def test_mismatched_trailing_length_stops_with_error(self) -> None:
        broken = bytearray(packet(1))
        broken[-4] ^= 0x04
        code, records, errors = self.show(self.write(section() + packet(0) + bytes(broken) + packet(2)))
        self.assertEqual(3, code)
        self.assertEqual(1, len(records))
        self.assertIn("末尾の長さが先頭と一致しません", errors)

    def test_unsupported_version_is_skipped_and_counted(self) -> None:
        path = self.write(section() + packet(0) + packet(1, version=2) + packet(2))
        code, records, errors = self.show(path)
        self.assertEqual(0, code)
        self.assertEqual([0, 2], [record["seq_num"] for record in records])
        self.assertIn("未対応の版の記録を 1 件", errors)

    def test_malformed_record_is_skipped_and_counted(self) -> None:
        # 必ず含まれる長さより短い記録ヘッダー、データより長い記録ヘッダー、記録ヘッダーに満たないデータ。
        too_long = bytearray(packet(1))
        struct.pack_into("<H", too_long, 28 + 2, 200)
        path = self.write(section() + packet(0, header_length=100) + bytes(too_long) + block(b"\1\1") + packet(3))
        code, records, errors = self.show(path)
        self.assertEqual(0, code)
        self.assertEqual([3], [record["seq_num"] for record in records])
        self.assertIn("内容が不正な記録を 3 件", errors)

    def test_other_link_type_and_other_blocks_are_ignored(self) -> None:
        other = section(link_type=1) + packet(0)
        statistics_block = struct.pack("<IIIIII", 5, 24, 0, 0, 0, 24)
        code, records, errors = self.show(self.write(other + section() + statistics_block + packet(1)))
        self.assertEqual(0, code)
        self.assertEqual([1], [record["seq_num"] for record in records])
        self.assertIn("porter の記録ではないパケットが 1 件", errors)

    def test_not_a_trace_file(self) -> None:
        for content, message in (
            (b"plain text file.....", "pcapng のファイルではありません"),
            (section(magic=0x4D3C2B1A), "リトル エンディアンの pcapng ではありません"),
        ):
            with self.subTest(message=message):
                code, records, errors = self.show(self.write(content))
                self.assertEqual(3, code)
                self.assertEqual([], records)
                self.assertIn(message, errors)

    def test_missing_file_and_empty_directory(self) -> None:
        code, _, errors = self.show(self.directory / "missing.pcapng")
        self.assertEqual(1, code)
        self.assertIn("読めません", errors)
        code, _, errors = self.show(self.directory)
        self.assertEqual(1, code)
        self.assertIn("記録ファイルがありません", errors)


class SummaryTest(TraceTestCase):
    def test_counts_by_path_and_reason(self) -> None:
        path = self.write(
            section()
            + packet(1, path=0)
            + packet(1, path=1)
            + packet(1, path=0, marks=RETRANSMIT)
            + packet(2, path=1, result=1)
            + packet(2, path=1, marks=RETRANSMIT, result=1)
            + packet(1, path=0, direction=RECV)
            + packet(1, path=1, direction=RECV)  # 同じ通番の重複は、再送に数えない。
            + packet(9, path=1, direction=RECV, result=20)
            + packet(9, path=1, direction=RECV, result=20)
            + packet(9, path=1, direction=RECV, result=22)
            + summary(5, 0)
        )
        _, output, _ = self.run_tool("summary", "--format", "jsonl", str(path))
        result = json.loads(output)
        self.assertTrue(result["complete"])
        rows = {
            (row["path_index"], row["direction"]): (
                row["records"], row["wire_bytes"], row["retransmitted"], row["send_failed"], row["discarded"],
            )
            for row in result["paths"]
        }  # fmt: skip
        self.assertEqual(
            {
                (0, "send"): (2, 192, 1, 0, {}),
                (1, "send"): (3, 288, 1, 2, {}),
                (0, "recv"): (1, 96, 0, 0, {}),
                (1, "recv"): (4, 384, 0, 0, {"REPLAY": 2, "REFUSED": 1}),
            },
            rows,
        )
        self.assertEqual({"CLOSED": 1}, result["services"][0]["summary_reasons"])

    def test_missing_records_make_summary_incomplete(self) -> None:
        cases = {
            "dropped": section() + packet(1) + summary(1, 3),
            "discarded": section() + packet(1) + summary(6, 0, 4),
            "unsupported": section() + packet(1, version=9),
            "tail": section() + packet(1)[:-1],
            "broken": section() + packet(1) + b"\0" * 16,
        }
        for name, content in cases.items():
            with self.subTest(name=name):
                path = self.write(content)
                _, output, _ = self.run_tool("summary", "--format", "jsonl", str(path))
                self.assertFalse(json.loads(output)["complete"])
                _, output, _ = self.run_tool("summary", str(path))
                self.assertIn("集計は不完全です", output)

    def test_text(self) -> None:
        path = self.write(
            section() + packet(1, marks=RETRANSMIT) + packet(2, direction=RECV, result=19) + summary(1, 3) + summary(5, 1)
        )
        _, output, _ = self.run_tool("summary", str(path))
        self.assertIn("service=1001 path=0 send: 1 件 96 バイト 再送=1 送信の失敗=0", output)
        self.assertIn("破棄の理由 AUTHENTICATION: 1 件", output)
        self.assertIn("service=1001: 欠落した記録=4 捨てた記録=0 集計の記録: CLOSED=1 DROPPED=1", output)


class MessagesTest(TraceTestCase):
    def assert_messages(self, expected: Sequence[tuple[int, int, str, bytes]], actual: Sequence[dict[str, object]]) -> None:
        self.assertEqual(
            [(first, last, reason, data.hex()) for first, last, reason, data in expected],
            [(item["first_seq"], item["last_seq"], item["reason"], item["data"]) for item in actual],
        )

    def test_packed_and_fragmented_messages(self) -> None:
        # 1 個の DATA に複数のメッセージを詰めたものと、余りの後に続きを詰めたもの。
        self.assert_messages(
            [(1, 1, "", b"one"), (1, 1, "", b""), (1, 3, "", b"ABCDEFG"), (3, 3, "", b"next")],
            self.messages(
                [
                    packet(1, element(b"one") + element(b"") + element(b"AB", MORE)),
                    packet(2, element(b"C", MORE | CONTINUATION) + element(b"DE", MORE | CONTINUATION)),
                    packet(3, element(b"FG", CONTINUATION) + element(b"next")),
                ]
            ),
        )

    def test_compressed_message(self) -> None:
        text = "圧縮したメッセージ ".encode("utf-8") * 200
        packed = compress(text)
        half = len(packed) // 2
        messages = self.messages(
            [
                packet(1, element(packed[:half], COMPRESSED | MORE)),
                packet(2, element(packed[half:], COMPRESSED | CONTINUATION)),
            ]
        )
        self.assert_messages([(1, 2, "", text)], messages)
        self.assertTrue(messages[0]["compressed"])

    def test_broken_compression(self) -> None:
        packed = compress(b"x" * 100)
        cases = {
            "short": packed[:7],
            "garbage": packed[:8] + b"\xff" * 10,
            "larger than declared": struct.pack(">Q", 99) + packed[8:],
            "smaller than declared": struct.pack(">Q", 101) + packed[8:],
            "over limit": struct.pack(">Q", 2**40) + packed[8:],
            "cut": packed[:-2],
        }
        for name, data in cases.items():
            with self.subTest(name=name):
                messages = self.messages([packet(1, element(data, COMPRESSED))])
                self.assert_messages([(1, 1, tool.REASON_BROKEN_COMPRESSION, data)], messages)

    def test_reordered_duplicated_and_multipath_records(self) -> None:
        self.assert_messages(
            [(1, 1, "", b"a"), (2, 3, "", b"bc"), (4, 4, "", b"d")],
            self.messages(
                [
                    packet(1, element(b"a"), path=0),
                    packet(3, element(b"c", CONTINUATION), path=0),
                    packet(1, element(b"a"), path=1, port=6000),
                    packet(4, element(b"d"), path=0),
                    packet(2, element(b"b", MORE), path=0, marks=RETRANSMIT),
                    packet(2, element(b"b", MORE), path=1, port=6000),
                ]
            ),
        )

    def test_retransmission_after_window_is_ignored(self) -> None:
        count = tool.REORDER_WINDOW + 10
        blocks = [packet(seq, element(b"m")) for seq in range(count)]
        blocks.append(packet(0, element(b"m"), marks=RETRANSMIT))
        messages = self.messages(blocks)
        self.assertEqual(list(range(count)), [message["first_seq"] for message in messages])

    def test_sequence_wraps_around(self) -> None:
        self.assert_messages(
            [(0xFFFFFFFF, 0, "", b"xy"), (1, 1, "", b"z")],
            self.messages(
                [
                    packet(0xFFFFFFFF, element(b"x", MORE)),
                    packet(1, element(b"z")),
                    packet(0, element(b"y", CONTINUATION)),
                ]
            ),
        )

    def test_missing_records_are_reported(self) -> None:
        self.assert_messages(
            [
                (1, 1, tool.REASON_MISSING_HEAD, b""),
                (3, 3, tool.REASON_MISSING_PACKET, b"head"),
                (5, 5, tool.REASON_MISSING_HEAD, b""),
                (6, 6, "", b"whole"),
                (7, 7, tool.REASON_MISSING_TAIL, b"last"),
            ],
            self.messages(
                [
                    packet(1, element(b"x", MORE | CONTINUATION)),
                    packet(2, element(b"y", CONTINUATION)),
                    packet(3, element(b"head", MORE)),
                    packet(5, element(b"tail", CONTINUATION)),
                    packet(6, element(b"whole")),
                    packet(7, element(b"last", MORE)),
                ]
            ),
        )

    def test_truncated_body_is_reported(self) -> None:
        first = element(b"one") + element(b"two-two", MORE)
        second = element(b"rest", CONTINUATION) + element(b"three")
        self.assert_messages(
            [(1, 1, "", b"one"), (1, 1, tool.REASON_TRUNCATED, b"two"), (3, 3, "", b"four")],
            self.messages(
                [
                    packet(1, first[:-4], body_size=len(first)),
                    packet(2, second[:10], body_size=10),
                    packet(3, element(b"four")),
                ]
            ),
        )

    def test_truncation_at_element_boundary_is_reported(self) -> None:
        body = element(b"one") + element(b"two")
        self.assert_messages(
            [(1, 1, "", b"one"), (1, 1, tool.REASON_TRUNCATED, b"")],
            self.messages([packet(1, body[:9], body_size=len(body))]),
        )

    def test_broken_element_is_reported(self) -> None:
        body = struct.pack(">HI", 0, 100) + b"short"
        self.assert_messages([(1, 1, tool.REASON_BROKEN_ELEMENT, b"short")], self.messages([packet(1, body)]))

    def test_unreadable_records_are_merged(self) -> None:
        encrypted = FLAG_DATA | FLAG_ENCRYPTED
        self.assert_messages(
            [
                (1, 2, tool.REASON_NO_BODY, b""),
                (3, 4, tool.REASON_ENCRYPTED, b""),
                (5, 5, "", b"plain"),
            ],
            self.messages(
                [
                    packet(1, body_size=10),
                    packet(2, body_size=20),
                    packet(3, b"cipher", flags=encrypted),
                    packet(4, b"cipher", flags=encrypted),
                    packet(5, element(b"plain"), flags=encrypted, marks=PLAINTEXT),
                ]
            ),
        )

    def test_streams_are_separated(self) -> None:
        messages = self.messages(
            [
                packet(1, element(b"A", MORE), session=1),
                packet(1, element(b"B", MORE), session=2),
                packet(1, element(b"C", MORE), session=1, direction=RECV),
                packet(1, element(b"D", MORE), session=1, service_id=7),
                packet(2, element(b"a", CONTINUATION), session=1),
                packet(2, element(b"b", CONTINUATION), session=2),
                packet(2, element(b"c", CONTINUATION), session=1, direction=RECV),
                packet(2, element(b"d", CONTINUATION), session=1, service_id=7),
            ]
        )
        self.assertEqual(["Aa", "Bb", "Cc", "Dd"], sorted(bytes.fromhex(str(item["data"])).decode() for item in messages))

    def test_server_sends_are_separated_by_peer(self) -> None:
        for service_type in (8, 11):
            with self.subTest(service_type=service_type):
                messages = self.messages(
                    [
                        packet(1, element(b"p"), port=6001, service_type=service_type),
                        packet(1, element(b"q"), port=6002, service_type=service_type),
                    ]
                )
                self.assertEqual(["70", "71"], [item["data"] for item in messages])

    def test_discarded_and_other_records_are_not_messages(self) -> None:
        self.assertEqual(
            [],
            self.messages(
                [
                    packet(1, element(b"x"), direction=RECV, result=20),
                    packet(2, b"\x02" * 8, flags=FLAG_PING),
                    packet(valid=0, direction=RECV, result=16),
                    summary(5, 0),
                ]
            ),
        )

    def test_text_preview(self) -> None:
        path = self.write(section() + packet(1, element(b"A\n" * 40)) + packet(2, body_size=5))
        _, output, errors = self.run_tool("messages", "--preview", "4", str(path))
        self.assertEqual(
            [
                "2025-12-24T00:00:00.123456789Z send service=1001 session=1a2b3c4d seq=1 size=80 410a410a... |A.A.|",
                "2025-12-24T00:00:00.123456789Z send service=1001 session=1a2b3c4d seq=2 "
                "組み立てられません: 本文を記録していない",
            ],
            output.splitlines(),
        )
        self.assertIn("メッセージ 1 件、組み立てられない範囲 1 件", errors)


class SampleTest(TraceTestCase):
    """porter が書き出したサンプルを読む。サンプルは make_porter_trace_samples.py で作る。"""

    def sample_systems(self) -> list[str]:
        systems = sorted(path.name.split("-")[0] for path in DATA_DIRECTORY.glob("*-sender.pcapng"))
        self.assertIn("linux", systems)
        return systems

    def test_messages_match_sent_content(self) -> None:
        expected = [sample.TEXT.encode("utf-8"), sample.FRAGMENTED, sample.COMPRESSED]
        for system in self.sample_systems():
            for role, direction in (("sender", SEND), ("receiver", RECV)):
                with self.subTest(system=system, role=role):
                    path = DATA_DIRECTORY / f"{system}-{role}.pcapng"
                    statistics = trace_format.ReadStatistics(path)
                    messages = list(tool.iterate_messages(trace_format.read_records(path, statistics)))
                    self.assertTrue(statistics.is_complete)
                    self.assertEqual(["", "", ""], [message.reason for message in messages])
                    self.assertEqual([False, False, True], [message.compressed for message in messages])
                    self.assertEqual({direction}, {message.key.direction for message in messages})
                    self.assertEqual(expected, [message.data.rstrip(b"\0") for message in messages])

    def test_systems_write_same_records(self) -> None:
        # 時刻、アドレス、ポート、セッションの識別子と、時間で件数が決まる PING などを除いて比べる。
        names = (
            "version", "kind", "header_length", "direction", "service_type", "path_index", "result", "record_flags",
            "valid_fields", "packet_flags", "wire_size", "body_size", "body_saved_size", "service_id", "seq_num",
        )  # fmt: skip
        contents: dict[str, list[tuple[object, ...]]] = {}
        for system in self.sample_systems():
            rows: list[tuple[object, ...]] = []
            for role in ("sender", "receiver"):
                path = DATA_DIRECTORY / f"{system}-{role}.pcapng"
                for record in trace_format.read_records(path, trace_format.ReadStatistics(path)):
                    if record.number("packet_flags") & (FLAG_DATA | FLAG_FIN):
                        rows.append((role, *(record.fields[name] for name in names), record.body))
            contents[system] = rows
        self.assertGreater(len(contents["linux"]), 0)
        for system, rows in contents.items():
            with self.subTest(system=system):
                self.assertEqual(contents["linux"], rows)


class ProcessTest(TraceTestCase):
    """子プロセスとして起動し、文字コードと終了コードを確かめる。"""

    def run_process(self, *arguments: str) -> subprocess.CompletedProcess[str]:
        environment = dict(os.environ, PYTHONIOENCODING="ascii", PYTHONSAFEPATH="1")
        return subprocess.run(
            [sys.executable, "-B", str(BIN_DIRECTORY / "porter_trace.py"), *arguments],
            text=True, encoding="utf-8", capture_output=True, env=environment, check=False,
        )  # fmt: skip

    def test_japanese_output_with_ascii_environment(self) -> None:
        path = self.write(section() + packet(1) + summary(1, 1) + b"\0" * 16)
        result = self.run_process("summary", str(path))
        self.assertEqual(3, result.returncode, result.stderr)
        self.assertIn("集計は不完全です", result.stdout)
        self.assertIn("不正です", result.stderr)

    def test_argument_error(self) -> None:
        self.assertEqual(2, self.run_process("unknown").returncode)
        self.assertEqual(2, self.run_process("show").returncode)


if __name__ == "__main__":
    unittest.main()
