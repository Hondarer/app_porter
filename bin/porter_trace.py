#!/usr/bin/env python3
"""porter の通信記録 (pcapng) を表示し、再送と記録の欠落を集計し、送ったメッセージを組み立てる。

操作は次の 3 つ。
  show      記録を 1 件 1 行で表示する。
  summary   経路ごとの送受信、再送、破棄の理由と、記録の欠落を集計する。
  messages  本文を残した DATA を通番の順に並べ、分割と圧縮を戻して、メッセージとして表示する。

入力には、記録ファイルと、記録ファイルのあるディレクトリを指定できる。
終了コードは、0 が成功、1 がファイルを読めない場合、2 が引数の誤り、3 が途中で壊れているファイルがある場合。
標準ライブラリだけを使う。詳細は app/porter/docs/trace-file-format.md を参照する。
"""

from __future__ import annotations

import argparse
import datetime
import heapq
import json
import os
import struct
import sys
import zlib
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable, Iterator, Optional, Sequence

# 埋め込み版 Python (._pth) はスクリプトのディレクトリを sys.path に入れないため、明示的に追加する。
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import porter_trace_format as trace_format  # noqa: E402
from porter_trace_format import ReadStatistics, TraceRecord  # noqa: E402

EXIT_SUCCESS = 0
EXIT_UNREADABLE = 1
EXIT_CORRUPTED = 3

ELEMENT_HEADER = struct.Struct(">HI")
ELEMENT_MORE_FRAGMENT = 0x0001
ELEMENT_COMPRESSED = 0x0002
ELEMENT_CONTINUATION = 0x0004
COMPRESSION_SIZE_HEADER = struct.Struct(">Q")
# 展開後の大きさの上限。porter のメッセージは 65,535 バイトまでであり、壊れた値で大きな領域を確保しない。
MAX_MESSAGE_SIZE = 1024 * 1024
# 通番の順に並べるために、読み終えずに保持するパケットの数。送信ウィンドウは最大 256 個である。
REORDER_WINDOW = 1024
PREVIEW_SIZE = 64

REASON_NO_BODY = "本文を記録していない"
REASON_ENCRYPTED = "本文が暗号化した表現で記録されている"
REASON_TRUNCATED = "本文の一部だけを記録している"
REASON_MISSING_PACKET = "途中の DATA の記録がない"
REASON_MISSING_HEAD = "メッセージの先頭の記録がない"
REASON_MISSING_TAIL = "メッセージの続きの記録がない"
REASON_BROKEN_ELEMENT = "ペイロード エレメントの長さが本文に合わない"
REASON_BROKEN_COMPRESSION = "圧縮したデータを展開できない"


def configure_output_encoding() -> None:
    """標準出力と標準エラー出力の文字コードを UTF-8 にする。"""
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")


def format_time(seconds: int, nanoseconds: int) -> str:
    """UTC の時刻を ISO 8601 の形で返す。日付で表せない値は、秒の数で返す。"""
    try:
        moment = datetime.datetime(1970, 1, 1) + datetime.timedelta(seconds=seconds)
    except OverflowError:
        return f"{seconds}.{nanoseconds:09d}"
    return f"{moment:%Y-%m-%dT%H:%M:%S}.{nanoseconds:09d}Z"


def named(value: int, names: dict[int, str]) -> str:
    return names.get(value, str(value))


# ---------------------------------------------------------------------------
# show
# ---------------------------------------------------------------------------


def record_to_json(record: TraceRecord) -> dict[str, object]:
    """記録ヘッダーの全項目を、名前の付いた値にする。値がない項目は null にする。"""
    result: dict[str, object] = {"file": record.path.name, "frame": record.frame}
    result.update(record.fields)
    return result


def record_to_text(record: TraceRecord) -> str:
    time_text = format_time(record.number("utc_sec"), record.number("utc_nsec"))
    service = f"service={record.fields['service_id']}"
    if record.kind == trace_format.KIND_SUMMARY:
        reason = named(record.number("reason"), trace_format.SUMMARY_REASON_NAMES)
        return (
            f"{time_text} 集計 {service} 理由={reason} "
            f"欠落した記録={record.fields['dropped_count']} 捨てた記録={record.fields['discarded_count']}"
        )
    parts = [
        time_text,
        named(record.number("direction"), trace_format.DIRECTION_NAMES),
        service,
        f"path={record.fields['path_index']}",
        named(record.number("service_type"), trace_format.SERVICE_TYPE_NAMES),
    ]
    if record.fields["peer_ipv4"] is not None:
        parts.append(f"peer={record.fields['peer_ipv4']}:{record.fields['peer_port']}")
    if record.fields["packet_flags"] is not None:
        names = trace_format.flag_names(record.number("packet_flags"), trace_format.PACKET_FLAG_NAMES)
        parts.append("|".join(names) or "0")
    if record.fields["session_id"] is not None:
        started = format_time(record.number("session_utc_sec"), record.number("session_utc_nsec"))
        parts.append(f"session={record.number('session_id'):08x}@{started}")
    if record.fields["member_id"] is not None:
        parts.append(f"member={record.fields['member_id']}")
    if record.fields["seq_num"] is not None:
        parts.append(f"seq={record.fields['seq_num']}")
    if record.fields["tx_counter"] is not None:
        parts.append(f"tx={(record.number('tx_counter_high') << 64) | record.number('tx_counter')}")
    parts.append(f"wire={record.fields['wire_size']}")
    parts.append(f"body={record.fields['body_saved_size']}/{record.fields['body_size']}")
    parts.append(f"result={named(record.number('result'), trace_format.RESULT_NAMES)}")
    marks = trace_format.flag_names(record.number("record_flags"), trace_format.RECORD_FLAG_NAMES)
    if marks:
        parts.append("[" + ",".join(marks) + "]")
    return " ".join(parts)


def command_show(records: Iterable[TraceRecord], options: argparse.Namespace) -> None:
    for record in records:
        if options.format == "jsonl":
            print(json.dumps(record_to_json(record), ensure_ascii=False))
        else:
            print(record_to_text(record))


# ---------------------------------------------------------------------------
# summary
# ---------------------------------------------------------------------------


@dataclass
class PathTotals:
    """1 つのサービスの 1 つの経路の、1 つの方向の件数。"""

    records: int = 0
    wire_bytes: int = 0
    failed: int = 0
    retransmitted: int = 0
    discarded: Counter = field(default_factory=Counter)


@dataclass
class ServiceTotals:
    """1 つのサービスの、記録そのものの欠落の件数。"""

    dropped: int = 0
    discarded: int = 0
    reasons: Counter = field(default_factory=Counter)


@dataclass
class Summary:
    paths: dict[tuple[int, int, int], PathTotals] = field(default_factory=dict)
    services: dict[int, ServiceTotals] = field(default_factory=dict)

    def add(self, record: TraceRecord) -> None:
        service = self.services.setdefault(record.number("service_id"), ServiceTotals())
        if record.kind == trace_format.KIND_SUMMARY:
            service.dropped += record.number("dropped_count")
            service.discarded += record.number("discarded_count")
            service.reasons[named(record.number("reason"), trace_format.SUMMARY_REASON_NAMES)] += 1
            return
        key = (record.number("service_id"), record.number("path_index"), record.number("direction"))
        totals = self.paths.setdefault(key, PathTotals())
        result = record.number("result")
        totals.records += 1
        totals.wire_bytes += record.number("wire_size")
        # 再送は、送信側が付けた印だけで数える。受信した通番の重複は、複数の経路への送出でも起きる。
        if record.number("record_flags") & trace_format.RECORD_FLAG_RETRANSMIT:
            totals.retransmitted += 1
        if result == trace_format.RESULT_SEND_FAILED:
            totals.failed += 1
        elif result != trace_format.RESULT_OK:
            totals.discarded[named(result, trace_format.RESULT_NAMES)] += 1

    @property
    def missing_records(self) -> int:
        return sum(service.dropped + service.discarded for service in self.services.values())


def summary_to_json(summary: Summary, files: Sequence[ReadStatistics]) -> dict[str, object]:
    return {
        "complete": summary.missing_records == 0 and all(item.is_complete for item in files),
        "paths": [
            {
                "service_id": service_id,
                "path_index": path_index,
                "direction": named(direction, trace_format.DIRECTION_NAMES),
                "records": totals.records,
                "wire_bytes": totals.wire_bytes,
                "send_failed": totals.failed,
                "retransmitted": totals.retransmitted,
                "discarded": dict(sorted(totals.discarded.items())),
            }
            for (service_id, path_index, direction), totals in sorted(summary.paths.items())
        ],
        "services": [
            {
                "service_id": service_id,
                "dropped_records": totals.dropped,
                "discarded_records": totals.discarded,
                "summary_reasons": dict(sorted(totals.reasons.items())),
            }
            for service_id, totals in sorted(summary.services.items())
        ],
        "files": [
            {
                "file": str(item.path),
                "records": item.records,
                "unsupported_records": item.unsupported_records,
                "malformed_records": item.malformed_records,
                "other_packets": item.other_packets,
                "incomplete_tail_bytes": item.incomplete_tail_bytes,
                "error": item.error,
            }
            for item in files
        ],
    }


def print_summary_text(summary: Summary, files: Sequence[ReadStatistics]) -> None:
    print("経路ごとの件数:")
    for (service_id, path_index, direction), totals in sorted(summary.paths.items()):
        line = (
            f"  service={service_id} path={path_index} {named(direction, trace_format.DIRECTION_NAMES)}: "
            f"{totals.records} 件 {totals.wire_bytes} バイト"
        )
        if direction == trace_format.DIRECTION_SEND:
            line += f" 再送={totals.retransmitted} 送信の失敗={totals.failed}"
        else:
            line += f" 破棄={sum(totals.discarded.values())}"
        print(line)
        for reason, count in sorted(totals.discarded.items()):
            print(f"    破棄の理由 {reason}: {count} 件")
    print("記録の欠落 (通信の損失ではなく、記録に残せなかった件数):")
    for service_id, service in sorted(summary.services.items()):
        reasons = " ".join(f"{name}={count}" for name, count in sorted(service.reasons.items())) or "なし"
        print(f"  service={service_id}: 欠落した記録={service.dropped} 捨てた記録={service.discarded} 集計の記録: {reasons}")
    if summary.missing_records == 0 and all(item.is_complete for item in files):
        print("集計は完全です。読み込んだファイルの記録をすべて数えました。")
    else:
        print("集計は不完全です。欠落した記録、または読めなかった記録があります。")


# ---------------------------------------------------------------------------
# messages
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class StreamKey:
    """1 つの通番の並びを共有する DATA のまとまり。"""

    service_id: int
    direction: int
    session: tuple[int, int, int]
    member_id: int
    destination: tuple[int, str, int]


@dataclass
class Message:
    """組み立てたメッセージ、または組み立てられなかった範囲。"""

    key: StreamKey
    record: TraceRecord
    first_seq: int
    last_seq: int
    data: bytes = b""
    compressed: bool = False
    reason: str = ""


@dataclass
class PartialMessage:
    record: TraceRecord
    first_seq: int
    compressed: bool
    fragments: list[bytes]


def stream_key(record: TraceRecord) -> StreamKey:
    """記録が属する通番の並びを求める。

    N 対 1 のサーバーと GROUP は、相手ごとに通番を付ける。記録に相手の識別子がないため、
    送信は経路と相手のアドレスの組ごとに分ける。このため、複数の経路へ送ったメッセージは経路ごとに表示する。
    そのほかの通信種別では、同じ通番の複数の経路への送出を 1 つにまとめる。
    """
    destination = (-1, "", 0)
    per_peer = (trace_format.SERVICE_TYPE_UNICAST_BIDIR_N1, trace_format.SERVICE_TYPE_UNICAST_RAW_GROUP)
    if record.number("direction") == trace_format.DIRECTION_SEND and record.number("service_type") in per_peer:
        destination = (record.number("path_index"), str(record.fields["peer_ipv4"]), record.number("peer_port"))
    return StreamKey(
        record.number("service_id"),
        record.number("direction"),
        (record.number("session_utc_sec"), record.number("session_utc_nsec"), record.number("session_id")),
        record.number("member_id"),
        destination,
    )


def readable_body(record: TraceRecord) -> bool:
    encrypted = record.number("packet_flags") & trace_format.PACKET_FLAG_ENCRYPTED
    return not encrypted or bool(record.number("record_flags") & trace_format.RECORD_FLAG_BODY_PLAINTEXT)


def body_quality(record: TraceRecord) -> tuple[bool, int]:
    """同じ通番の記録のうち、どれを使うかを決める値。本文を読めて、保存した長さが長いものを選ぶ。"""
    return (readable_body(record), len(record.body))


class MessageStream:
    """1 つの通番の並びの DATA を、通番の順に並べて組み立てる。"""

    def __init__(self, key: StreamKey) -> None:
        self.key = key
        self.pending: dict[int, TraceRecord] = {}
        self.order: list[int] = []
        self.last_sequence: Optional[int] = None  # 最後に読んだ記録の、循環をほどいた通番。
        self.next_sequence: Optional[int] = None  # 次に組み立てる、循環をほどいた通番。
        self.partial: Optional[PartialMessage] = None
        self.skipping = False  # 先頭のないメッセージの残りを読み飛ばしている。
        self.unreadable: Optional[Message] = None  # 続けて読めないパケットを 1 行にまとめるための範囲。

    def add(self, record: TraceRecord) -> Iterator[Message]:
        sequence = self._unwrap(record.number("seq_num"))
        if self.next_sequence is not None and sequence < self.next_sequence:
            return  # 組み立てを終えた通番の、再送またはほかの経路の記録。
        known = self.pending.get(sequence)
        if known is not None:
            if body_quality(record) > body_quality(known):
                self.pending[sequence] = record
            return
        self.pending[sequence] = record
        heapq.heappush(self.order, sequence)
        while len(self.order) > REORDER_WINDOW:
            yield from self._take()

    def finish(self) -> Iterator[Message]:
        while self.order:
            yield from self._take()
        if self.partial is not None:
            yield self._abandon(REASON_MISSING_TAIL)
        if self.unreadable is not None:
            yield self.unreadable
            self.unreadable = None

    def _unwrap(self, raw_sequence: int) -> int:
        """32 ビットで循環する通番を、直前の記録との差で広げる。"""
        if self.last_sequence is None:
            self.last_sequence = raw_sequence
        else:
            difference = (raw_sequence - self.last_sequence) & 0xFFFFFFFF
            if difference >= 0x80000000:
                difference -= 0x100000000
            self.last_sequence += difference
        return self.last_sequence

    def _take(self) -> Iterator[Message]:
        sequence = heapq.heappop(self.order)
        record = self.pending.pop(sequence)
        if self.next_sequence is not None and sequence != self.next_sequence:
            if self.partial is not None:
                yield self._abandon(REASON_MISSING_PACKET)
            self.skipping = False
        self.next_sequence = sequence + 1
        reason = self._unreadable_reason(record)
        if reason:
            if self.partial is not None:
                yield self._abandon(reason)
            yield from self._extend_unreadable(record, reason)
            self.skipping = False
            return
        yield from self._parse_elements(record)

    @staticmethod
    def _unreadable_reason(record: TraceRecord) -> str:
        if record.number("body_size") == 0:
            return ""
        if not record.body:
            return REASON_NO_BODY
        if not readable_body(record):
            return REASON_ENCRYPTED
        return ""

    def _extend_unreadable(self, record: TraceRecord, reason: str) -> Iterator[Message]:
        sequence = record.number("seq_num")
        if self.unreadable is not None:
            expected = (self.unreadable.last_seq + 1) & 0xFFFFFFFF
            if self.unreadable.reason == reason and expected == sequence:
                self.unreadable.last_seq = sequence
                return
            yield self.unreadable
        self.unreadable = Message(self.key, record, sequence, sequence, reason=reason)

    def _abandon(self, reason: str) -> Message:
        """組み立ての途中のメッセージを、理由を付けて終える。"""
        partial = self.partial
        assert partial is not None
        self.partial = None
        last_sequence = ((self.next_sequence or 1) - 1) & 0xFFFFFFFF
        return Message(
            self.key,
            partial.record,
            partial.first_seq,
            last_sequence,
            b"".join(partial.fragments),
            partial.compressed,
            reason,
        )

    def _parse_elements(self, record: TraceRecord) -> Iterator[Message]:
        if self.unreadable is not None:
            yield self.unreadable
            self.unreadable = None
        body = record.body
        sequence = record.number("seq_num")
        truncated = len(body) < record.number("body_size")
        offset = 0
        while offset < len(body):
            if len(body) - offset < ELEMENT_HEADER.size:
                yield from self._broken(record, truncated, 0, b"")
                return
            flags, size = ELEMENT_HEADER.unpack_from(body, offset)
            offset += ELEMENT_HEADER.size
            data = body[offset : offset + size]
            offset += size
            if len(data) < size:
                yield from self._broken(record, truncated, flags, data)
                return
            yield from self._add_element(record, sequence, flags, data)
        if truncated:
            yield from self._broken(record, truncated, 0, b"")

    def _broken(self, record: TraceRecord, truncated: bool, flags: int, data: bytes) -> Iterator[Message]:
        """本文の途中で読めなくなったときに、途中のメッセージを理由付きで終える。"""
        reason = REASON_TRUNCATED if truncated else REASON_BROKEN_ELEMENT
        if self.partial is not None and (flags & ELEMENT_CONTINUATION or not data):
            self.partial.fragments.append(data)
            yield self._abandon(reason)
        else:
            if self.partial is not None:
                yield self._abandon(REASON_MISSING_TAIL)
            sequence = record.number("seq_num")
            yield Message(
                self.key, record, sequence, sequence, data, bool(flags & ELEMENT_COMPRESSED), reason
            )
        self.skipping = True

    def _add_element(self, record: TraceRecord, sequence: int, flags: int, data: bytes) -> Iterator[Message]:
        compressed = bool(flags & ELEMENT_COMPRESSED)
        if flags & ELEMENT_CONTINUATION:
            if self.partial is None:
                if not self.skipping:
                    yield Message(self.key, record, sequence, sequence, b"", compressed, REASON_MISSING_HEAD)
                self.skipping = bool(flags & ELEMENT_MORE_FRAGMENT)
                return
            self.partial.fragments.append(data)
        else:
            if self.partial is not None:
                yield self._abandon(REASON_MISSING_TAIL)
            self.skipping = False
            self.partial = PartialMessage(record, sequence, compressed, [data])
        if flags & ELEMENT_MORE_FRAGMENT:
            return
        partial = self.partial
        self.partial = None
        yield complete_message(self.key, partial, sequence)


def complete_message(key: StreamKey, partial: PartialMessage, last_sequence: int) -> Message:
    data = b"".join(partial.fragments)
    message = Message(key, partial.record, partial.first_seq, last_sequence, data, partial.compressed)
    if partial.compressed:
        expanded = decompress(data)
        if expanded is None:
            message.reason = REASON_BROKEN_COMPRESSION
        else:
            message.data = expanded
    return message


def decompress(data: bytes) -> Optional[bytes]:
    """圧縮したメッセージを展開する。先頭の 8 バイトの大きさと一致しない場合は None を返す。"""
    if len(data) < COMPRESSION_SIZE_HEADER.size:
        return None
    (expected,) = COMPRESSION_SIZE_HEADER.unpack_from(data)
    if expected > MAX_MESSAGE_SIZE:
        return None
    expander = zlib.decompressobj(wbits=-15)
    try:
        # 上限を 1 バイト超えるまで展開し、宣言より長いデータを見分ける。
        expanded = expander.decompress(data[COMPRESSION_SIZE_HEADER.size :], expected + 1)
    except zlib.error:
        return None
    if len(expanded) != expected or not expander.eof:
        return None
    return expanded


def iterate_messages(records: Iterable[TraceRecord]) -> Iterator[Message]:
    streams: dict[StreamKey, MessageStream] = {}
    for record in records:
        if record.kind != trace_format.KIND_PACKET or record.fields["seq_num"] is None:
            continue
        # 破棄した入力は、受け取ったメッセージに含めない。送信に失敗した記録は、送ろうとした内容として含める。
        if record.number("result") >= trace_format.RESULT_DISCARD_BASE:
            continue
        if not record.number("packet_flags") & trace_format.PACKET_FLAG_DATA:
            continue
        key = stream_key(record)
        stream = streams.get(key)
        if stream is None:
            stream = streams[key] = MessageStream(key)
        yield from stream.add(record)
    for stream in streams.values():
        yield from stream.finish()


def message_to_json(message: Message) -> dict[str, object]:
    record = message.record
    return {
        "file": record.path.name,
        "frame": record.frame,
        "utc_sec": record.fields["utc_sec"],
        "utc_nsec": record.fields["utc_nsec"],
        "direction": named(message.key.direction, trace_format.DIRECTION_NAMES),
        "service_id": message.key.service_id,
        "path_index": record.fields["path_index"],
        "peer_ipv4": record.fields["peer_ipv4"],
        "peer_port": record.fields["peer_port"],
        "session_id": message.key.session[2],
        "member_id": record.fields["member_id"],
        "first_seq": message.first_seq,
        "last_seq": message.last_seq,
        "compressed": message.compressed,
        "complete": message.reason == "",
        "reason": message.reason,
        "size": len(message.data),
        "data": message.data.hex(),
    }


def message_to_text(message: Message, preview_size: int) -> str:
    record = message.record
    sequence = str(message.first_seq)
    if message.last_seq != message.first_seq:
        sequence += f"-{message.last_seq}"
    parts = [
        format_time(record.number("utc_sec"), record.number("utc_nsec")),
        named(message.key.direction, trace_format.DIRECTION_NAMES),
        f"service={message.key.service_id}",
        f"session={message.key.session[2]:08x}",
        f"seq={sequence}",
    ]
    if message.reason:
        parts.append(f"組み立てられません: {message.reason}")
        if message.data:
            parts.append(f"(読めた分 {len(message.data)} バイト)")
    else:
        parts.append(f"size={len(message.data)}")
    if message.compressed:
        parts.append("圧縮")
    if message.data and preview_size > 0:
        preview = message.data[:preview_size]
        printable = "".join(chr(octet) if 0x20 <= octet < 0x7F else "." for octet in preview)
        suffix = "..." if len(message.data) > preview_size else ""
        parts.append(f"{preview.hex()}{suffix} |{printable}|")
    return " ".join(parts)


def command_messages(records: Iterable[TraceRecord], options: argparse.Namespace) -> None:
    complete = 0
    incomplete = 0
    for message in iterate_messages(records):
        if message.reason:
            incomplete += 1
        else:
            complete += 1
        if options.format == "jsonl":
            print(json.dumps(message_to_json(message), ensure_ascii=False))
        else:
            print(message_to_text(message, options.preview))
    print(f"メッセージ {complete} 件、組み立てられない範囲 {incomplete} 件", file=sys.stderr)


# ---------------------------------------------------------------------------
# 共通
# ---------------------------------------------------------------------------


def read_all(
    paths: Sequence[Path], statistics: list[ReadStatistics], service_id: Optional[int]
) -> Iterator[TraceRecord]:
    for path in paths:
        item = ReadStatistics(path)
        statistics.append(item)
        try:
            for record in trace_format.read_records(path, item):
                if service_id is None or record.fields["service_id"] == service_id:
                    yield record
        except OSError as error:
            item.error = f"読めません: {error}"
            item.unreadable = True


def report_files(statistics: Sequence[ReadStatistics]) -> int:
    """読み飛ばした記録と、読めなかった部分を標準エラー出力へ示し、終了コードを返す。"""
    code = EXIT_SUCCESS
    for item in statistics:
        if item.unsupported_records:
            print(f"{item.path}: 未対応の版の記録を {item.unsupported_records} 件読み飛ばしました", file=sys.stderr)
        if item.malformed_records:
            print(f"{item.path}: 内容が不正な記録を {item.malformed_records} 件読み飛ばしました", file=sys.stderr)
        if item.other_packets:
            print(f"{item.path}: porter の記録ではないパケットが {item.other_packets} 件あります", file=sys.stderr)
        if item.incomplete_tail_bytes:
            print(
                f"{item.path}: 末尾の {item.incomplete_tail_bytes} バイトは書き終えていない記録のため、読み飛ばしました",
                file=sys.stderr,
            )
        if item.error:
            print(f"{item.path}: {item.error}", file=sys.stderr)
            if item.unreadable:
                code = EXIT_UNREADABLE
            elif code == EXIT_SUCCESS:
                code = EXIT_CORRUPTED
    return code


def parse_arguments(arguments: Sequence[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="porter の通信記録を表示し、集計する。")
    commands = parser.add_subparsers(dest="command", required=True)
    descriptions = {
        "show": "記録を 1 件 1 行で表示する。",
        "summary": "経路ごとの件数と、記録の欠落を集計する。",
        "messages": "本文を残した DATA から、メッセージを組み立てる。",
    }
    for name, description in descriptions.items():
        command = commands.add_parser(name, help=description, description=description)
        command.add_argument("paths", nargs="+", metavar="PATH", help="記録ファイル、またはそのディレクトリ")
        command.add_argument("--format", choices=("text", "jsonl"), default="text", help="出力の形式 (既定は text)")
        command.add_argument("--service", type=int, metavar="ID", help="このサービス ID の記録だけを対象にする")
        if name == "messages":
            command.add_argument(
                "--preview", type=int, default=PREVIEW_SIZE, metavar="N",
                help=f"text で表示するデータのバイト数 (既定は {PREVIEW_SIZE}。0 で表示しない)",
            )
    return parser.parse_args(arguments)


def run(options: argparse.Namespace) -> int:
    paths = trace_format.trace_file_paths(options.paths)
    if not paths:
        print("指定したディレクトリに記録ファイルがありません", file=sys.stderr)
        return EXIT_UNREADABLE
    statistics: list[ReadStatistics] = []
    records = read_all(paths, statistics, options.service)
    if options.command == "show":
        command_show(records, options)
    elif options.command == "messages":
        command_messages(records, options)
    else:
        summary = Summary()
        for record in records:
            summary.add(record)
        if options.format == "jsonl":
            print(json.dumps(summary_to_json(summary, statistics), ensure_ascii=False))
        else:
            print_summary_text(summary, statistics)
    return report_files(statistics)


def main(arguments: Sequence[str]) -> int:
    configure_output_encoding()
    options = parse_arguments(arguments)
    try:
        code = run(options)
        sys.stdout.flush()
        return code
    except BrokenPipeError:
        # head などの読み手が先に終えた。終了時の書き出しで同じ例外を起こさないよう、出力先を外す。
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        return EXIT_SUCCESS


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
