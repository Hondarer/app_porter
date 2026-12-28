#!/usr/bin/env python3
"""porter の通信記録 (pcapng) を 1 件ずつ読み、記録ヘッダーの項目に分けるモジュール。

形式の仕様は app/porter/docs/trace-file-format.md を参照する。標準ライブラリだけを使う。
ファイルは先頭から 1 ブロックずつ読み、全体をメモリに載せない。
"""

from __future__ import annotations

import os
import re
import struct
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO, Iterator, Optional, Sequence, Union

LINKTYPE = 147
FORMAT_VERSION = 1
KIND_PACKET = 1
KIND_SUMMARY = 2

BLOCK_SECTION_HEADER = 0x0A0D0D0A
BLOCK_INTERFACE_DESCRIPTION = 0x00000001
BLOCK_ENHANCED_PACKET = 0x00000006
BYTE_ORDER_MAGIC = 0x1A2B3C4D
BLOCK_OVERHEAD = 12  # 種別、ブロックの長さ、末尾のブロックの長さ。
ENHANCED_PACKET_FIXED_SIZE = 20  # インターフェイスの番号から、元の長さまで。
# 壊れたブロックの長さで大きな領域を確保しないための上限。記録 1 件は 64 KiB と少しに収まる。
MAX_BLOCK_SIZE = 16 * 1024 * 1024

DIRECTION_SEND = 1
DIRECTION_RECV = 2
DIRECTION_NAMES = {DIRECTION_SEND: "send", DIRECTION_RECV: "recv"}

RESULT_OK = 0
RESULT_SEND_FAILED = 1
RESULT_DISCARD_BASE = 16
RESULT_NAMES = {
    0: "OK",
    1: "SEND_FAILED",
    16: "MALFORMED",
    17: "SERVICE_MISMATCH",
    18: "SOURCE_MISMATCH",
    19: "AUTHENTICATION",
    20: "REPLAY",
    21: "SESSION",
    22: "REFUSED",
    23: "PEER_LIMIT",
    24: "RESOURCE",
    25: "TOO_LARGE",
    26: "BLOCKED",
}

SERVICE_TYPE_UNICAST_BIDIR_N1 = 8
SERVICE_TYPE_UNICAST_RAW_GROUP = 11
SERVICE_TYPE_NAMES = {
    1: "unicast_raw",
    2: "multicast_raw",
    3: "broadcast_raw",
    4: "unicast",
    5: "multicast",
    6: "broadcast",
    7: "unicast_bidir",
    8: "unicast_bidir_n1",
    9: "tcp",
    10: "tcp_bidir",
    11: "unicast_raw_group",
}

RECORD_FLAG_RETRANSMIT = 0x0001
RECORD_FLAG_BODY_PLAINTEXT = 0x0002
RECORD_FLAG_NAMES = ((RECORD_FLAG_RETRANSMIT, "RETRANSMIT"), (RECORD_FLAG_BODY_PLAINTEXT, "PLAINTEXT"))

VALID_PACKET_FLAGS = 0x0001
VALID_SESSION = 0x0002
VALID_SEQ_NUM = 0x0004
VALID_TX_COUNTER = 0x0008
VALID_PEER = 0x0010
VALID_MEMBER = 0x0020

PACKET_FLAG_DATA = 0x0001
PACKET_FLAG_ENCRYPTED = 0x0020
PACKET_FLAG_NAMES = (
    (0x0001, "DATA"),
    (0x0002, "NACK"),
    (0x0004, "PING"),
    (0x0008, "REJECT"),
    (0x0010, "FIN"),
    (0x0020, "ENCRYPTED"),
    (0x0040, "FIN_TARGET_VALID"),
    (0x0080, "FIN_ACK"),
    (0x0100, "REPORT"),
    (0x0200, "HANDSHAKE"),
    (0x0400, "KEY"),
    (0x0800, "FLOW_CONTROL"),
    (0x1000, "SEND_LIMIT"),
    (0x2000, "KEY_ACK"),
)

SUMMARY_REASON_NAMES = {
    1: "DROPPED",
    2: "DISABLED",
    3: "STALLED",
    4: "OUTPUT_FAILURE",
    5: "CLOSED",
    6: "CLOSE_DEADLINE",
    7: "LOW_DISK_SPACE",
}

# 記録ヘッダーの項目: (名前, オフセット, struct の書式, 有効な項目のビット)。
# 有効な項目のビットが立っていない項目と、記録ヘッダーの長さに含まれない項目は、値がないものとして扱う。
PACKET_FIELDS = (
    ("version", 0, "B", 0),
    ("kind", 1, "B", 0),
    ("header_length", 2, "H", 0),
    ("direction", 4, "B", 0),
    ("service_type", 5, "B", 0),
    ("path_index", 6, "B", 0),
    ("result", 7, "B", 0),
    ("record_flags", 8, "H", 0),
    ("valid_fields", 10, "H", 0),
    ("packet_flags", 12, "H", VALID_PACKET_FLAGS),
    ("peer_port", 14, "H", VALID_PEER),
    ("peer_ipv4", 16, "4s", VALID_PEER),
    ("wire_size", 20, "I", 0),
    ("body_size", 24, "I", 0),
    ("body_saved_size", 28, "I", 0),
    ("service_id", 32, "q", 0),
    ("utc_sec", 40, "q", 0),
    ("utc_nsec", 48, "q", 0),
    ("monotonic_sec", 56, "q", 0),
    ("monotonic_nsec", 64, "q", 0),
    ("session_utc_sec", 72, "q", VALID_SESSION),
    ("session_utc_nsec", 80, "q", VALID_SESSION),
    ("session_id", 88, "I", VALID_SESSION),
    ("seq_num", 92, "I", VALID_SEQ_NUM),
    ("tx_counter", 96, "Q", VALID_TX_COUNTER),
    ("member_id", 104, "I", VALID_MEMBER),
    ("tx_counter_high", 108, "I", VALID_TX_COUNTER),
)
SUMMARY_FIELDS = (
    ("version", 0, "B", 0),
    ("kind", 1, "B", 0),
    ("header_length", 2, "H", 0),
    ("reason", 4, "B", 0),
    ("service_id", 8, "q", 0),
    ("utc_sec", 16, "q", 0),
    ("utc_nsec", 24, "q", 0),
    ("monotonic_sec", 32, "q", 0),
    ("monotonic_nsec", 40, "q", 0),
    ("dropped_count", 48, "Q", 0),
    ("discarded_count", 56, "Q", 0),
)
# 版 1 の記録ヘッダーに必ず含まれる長さ。これより短い記録は読み飛ばす。
PACKET_HEADER_MIN_SIZE = 104
SUMMARY_HEADER_MIN_SIZE = 64

FILE_NAME_PATTERN = re.compile(r"^(porter-trace-.+)-(\d+)\.pcapng$")

FieldValue = Union[int, str, None]


class TraceFormatError(Exception):
    """記録ファイルとして読み続けられない内容を表す。"""


@dataclass
class TraceRecord:
    """パケットの記録、または集計の記録 1 件。"""

    path: Path
    frame: int
    kind: int
    fields: dict[str, FieldValue]
    body: bytes = b""

    def number(self, name: str) -> int:
        """値がない項目は 0 として返す。"""
        value = self.fields.get(name)
        return value if isinstance(value, int) else 0


@dataclass
class ReadStatistics:
    """1 ファイルを読んだ結果のうち、記録として返さなかったものの件数。"""

    path: Path
    records: int = 0
    unsupported_records: int = 0
    malformed_records: int = 0
    other_packets: int = 0
    incomplete_tail_bytes: int = 0
    error: str = ""
    unreadable: bool = False

    @property
    def is_complete(self) -> bool:
        return (
            self.unsupported_records == 0
            and self.malformed_records == 0
            and self.incomplete_tail_bytes == 0
            and self.error == ""
        )


def flag_names(value: int, table: Sequence[tuple[int, str]]) -> list[str]:
    """ビットの名前の一覧を返す。名前のないビットは、まとめて 16 進で返す。"""
    names = [name for bit, name in table if value & bit]
    unknown = value & ~sum(bit for bit, _ in table)
    if unknown:
        names.append(f"0x{unknown:04x}")
    return names


def trace_file_paths(arguments: Sequence[str]) -> list[Path]:
    """引数のファイルとディレクトリを、記録ファイルの一覧にする。

    ディレクトリは、直下の porter-trace-*.pcapng を対象とする。
    同じ起動のファイルは、連番の順に並べる。
    """
    paths: list[Path] = []
    for argument in arguments:
        path = Path(argument)
        if path.is_dir():
            paths.extend(sorted(path.glob("porter-trace-*.pcapng"), key=_file_order))
        else:
            paths.append(path)
    return paths


def _file_order(path: Path) -> tuple[str, int, str]:
    match = FILE_NAME_PATTERN.match(path.name)
    if match is None:
        return (path.name, 0, path.name)
    return (match.group(1), int(match.group(2)), path.name)


def read_records(path: Path, statistics: ReadStatistics) -> Iterator[TraceRecord]:
    """記録ファイルの記録を、先頭から 1 件ずつ返す。

    末尾の不完全なブロックは、件数に含めずに statistics へ残す。
    途中のブロックの長さが不正な場合は、その位置で終え、statistics.error に理由を残す。
    """
    with open(path, "rb") as stream:
        yield from _read_blocks(stream, os.fstat(stream.fileno()).st_size, statistics)


def _read_blocks(stream: BinaryIO, file_size: int, statistics: ReadStatistics) -> Iterator[TraceRecord]:
    offset = 0
    frame = 0
    link_types: list[int] = []
    has_section = False

    while offset < file_size:
        remaining = file_size - offset
        head = stream.read(min(BLOCK_OVERHEAD, remaining))
        if len(head) < 8:
            statistics.incomplete_tail_bytes = remaining
            return
        block_type, block_size = struct.unpack_from("<II", head)
        if block_type == BLOCK_SECTION_HEADER:
            if len(head) < BLOCK_OVERHEAD:
                statistics.incomplete_tail_bytes = remaining
                return
            if struct.unpack_from("<I", head, 8)[0] != BYTE_ORDER_MAGIC:
                statistics.error = f"位置 {offset}: リトル エンディアンの pcapng ではありません"
                return
            link_types = []
            has_section = True
        elif not has_section:
            statistics.error = "pcapng のファイルではありません"
            return
        if block_size < BLOCK_OVERHEAD or block_size % 4 != 0 or block_size > MAX_BLOCK_SIZE:
            statistics.error = f"位置 {offset}: ブロックの長さ {block_size} が不正です"
            return
        if block_size > remaining:
            statistics.incomplete_tail_bytes = remaining
            return
        block = head + stream.read(block_size - len(head))
        if len(block) < block_size:
            statistics.incomplete_tail_bytes = remaining
            return
        if struct.unpack_from("<I", block, block_size - 4)[0] != block_size:
            statistics.error = f"位置 {offset}: ブロックの末尾の長さが先頭と一致しません"
            return
        if block_type == BLOCK_INTERFACE_DESCRIPTION and block_size >= 20:
            link_types.append(struct.unpack_from("<H", block, 8)[0])
        elif block_type == BLOCK_ENHANCED_PACKET:
            frame += 1
            record = _parse_enhanced_packet(block, frame, link_types, statistics)
            if record is not None:
                statistics.records += 1
                yield record
        offset += block_size


def _parse_enhanced_packet(
    block: bytes, frame: int, link_types: Sequence[int], statistics: ReadStatistics
) -> Optional[TraceRecord]:
    if len(block) < BLOCK_OVERHEAD + ENHANCED_PACKET_FIXED_SIZE:
        statistics.malformed_records += 1
        return None
    interface, _, _, captured_size, _ = struct.unpack_from("<IIIII", block, 8)
    if captured_size > len(block) - BLOCK_OVERHEAD - ENHANCED_PACKET_FIXED_SIZE:
        statistics.malformed_records += 1
        return None
    if interface >= len(link_types) or link_types[interface] != LINKTYPE:
        statistics.other_packets += 1
        return None
    return parse_record(block[28 : 28 + captured_size], frame, statistics)


def parse_record(data: bytes, frame: int, statistics: ReadStatistics) -> Optional[TraceRecord]:
    """記録ヘッダーと観測データを 1 件の記録にする。読めない記録は、件数に数えて None を返す。"""
    if len(data) < 4:
        statistics.malformed_records += 1
        return None
    version, kind, header_length = struct.unpack_from("<BBH", data)
    if version != FORMAT_VERSION or kind not in (KIND_PACKET, KIND_SUMMARY):
        statistics.unsupported_records += 1
        return None
    minimum = PACKET_HEADER_MIN_SIZE if kind == KIND_PACKET else SUMMARY_HEADER_MIN_SIZE
    if header_length < minimum or header_length > len(data):
        statistics.malformed_records += 1
        return None
    table = PACKET_FIELDS if kind == KIND_PACKET else SUMMARY_FIELDS
    fields = _parse_fields(table, data, header_length)
    body = b""
    if kind == KIND_PACKET:
        saved_size = fields["body_saved_size"]
        assert isinstance(saved_size, int)
        body = data[header_length : header_length + saved_size]
    return TraceRecord(statistics.path, frame, kind, fields, body)


def _parse_fields(
    table: Sequence[tuple[str, int, str, int]], data: bytes, header_length: int
) -> dict[str, FieldValue]:
    fields: dict[str, FieldValue] = {}
    valid = 0
    for name, offset, code, required in table:
        value: FieldValue = None
        size = struct.calcsize("<" + code)
        if offset + size <= header_length:
            raw = struct.unpack_from("<" + code, data, offset)[0]
            if name == "valid_fields":
                valid = raw
            if required == 0 or valid & required:
                value = ".".join(str(octet) for octet in raw) if code == "4s" else raw
        fields[name] = value
    return fields
