-- porter の通信記録 (pcapng、LINKTYPE_USER0) を表示する、Wireshark の解析器。
--
-- 対象は Wireshark と tshark の 4.4 以降。形式の仕様と使い方は app/porter/docs/trace-file-format.md を参照する。
--   tshark -X lua_script:porter_trace.lua -r <記録ファイル> -V
-- 記録ヘッダーの全項目をフィールドにし、読める本文からメッセージを組み立てる。
-- フィールドの名前は、porter_trace.py show --format jsonl の項目の名前に porter_trace. を付けたものと同じ。
--
-- see: https://www.wireshark.org/docs/wsdg_html_chunked/wsluarm.html

local FORMAT_VERSION = 1
local KIND_PACKET = 1
local KIND_SUMMARY = 2
local PACKET_HEADER_MIN_SIZE = 104
local SUMMARY_HEADER_MIN_SIZE = 64

local DIRECTION_SEND = 1
local RESULT_DISCARD_BASE = 16
local MARK_PLAINTEXT = 0x0002
local PACKET_FLAG_DATA = 0x0001
local PACKET_FLAG_ENCRYPTED = 0x0020

local VALID_PACKET_FLAGS = 0x0001
local VALID_SESSION = 0x0002
local VALID_SEQ_NUM = 0x0004
local VALID_TX_COUNTER = 0x0008
local VALID_PEER = 0x0010
local VALID_MEMBER = 0x0020

local ELEMENT_HEADER_SIZE = 6
local ELEMENT_MORE_FRAGMENT = 0x0001
local ELEMENT_COMPRESSED = 0x0002
local ELEMENT_CONTINUATION = 0x0004
local COMPRESSION_SIZE_HEADER = 8
-- 展開後の大きさの上限。壊れた値で大きな領域を確保しない (porter_trace.py と同じ値)。
local MAX_MESSAGE_SIZE = 1024 * 1024

local kind_names = { [1] = "パケットの記録", [2] = "集計の記録" }
local direction_names = { [1] = "send", [2] = "recv" }
local service_type_names = {
    [1] = "unicast_raw", [2] = "multicast_raw", [3] = "broadcast_raw", [4] = "unicast", [5] = "multicast",
    [6] = "broadcast", [7] = "unicast_bidir", [8] = "unicast_bidir_n1", [9] = "tcp", [10] = "tcp_bidir",
    [11] = "unicast_raw_group",
}
-- N 対 1 のサーバーと GROUP は、相手ごとに通番を付ける。
local per_peer_service_types = { [8] = true, [11] = true }
local result_names = {
    [0] = "OK", [1] = "SEND_FAILED", [16] = "MALFORMED", [17] = "SERVICE_MISMATCH", [18] = "SOURCE_MISMATCH",
    [19] = "AUTHENTICATION", [20] = "REPLAY", [21] = "SESSION", [22] = "REFUSED", [23] = "PEER_LIMIT",
    [24] = "RESOURCE", [25] = "TOO_LARGE", [26] = "BLOCKED",
}
local reason_names = {
    [1] = "DROPPED", [2] = "DISABLED", [3] = "STALLED", [4] = "OUTPUT_FAILURE", [5] = "CLOSED",
    [6] = "CLOSE_DEADLINE", [7] = "LOW_DISK_SPACE",
}
local packet_flag_names = {
    { 0x0001, "DATA" }, { 0x0002, "NACK" }, { 0x0004, "PING" }, { 0x0008, "REJECT" }, { 0x0010, "FIN" },
    { 0x0020, "ENCRYPTED" }, { 0x0040, "FIN_TARGET_VALID" }, { 0x0080, "FIN_ACK" }, { 0x0100, "REPORT" },
    { 0x0200, "HANDSHAKE" }, { 0x0400, "KEY" }, { 0x0800, "FLOW_CONTROL" }, { 0x1000, "SEND_LIMIT" },
    { 0x2000, "KEY_ACK" },
}

local porter_trace = Proto("porter_trace", "porter 通信記録")
local f = {
    version = ProtoField.uint8("porter_trace.version", "記録ヘッダーの版"),
    kind = ProtoField.uint8("porter_trace.kind", "記録の種類", base.DEC, kind_names),
    header_length = ProtoField.uint16("porter_trace.header_length", "記録ヘッダーの長さ"),
    direction = ProtoField.uint8("porter_trace.direction", "方向", base.DEC, direction_names),
    service_type = ProtoField.uint8("porter_trace.service_type", "通信種別", base.DEC, service_type_names),
    path_index = ProtoField.uint8("porter_trace.path_index", "経路の番号"),
    result = ProtoField.uint8("porter_trace.result", "結果", base.DEC, result_names),
    record_flags = ProtoField.uint16("porter_trace.record_flags", "記録の印", base.HEX),
    retransmit = ProtoField.bool("porter_trace.record_flags.retransmit", "再送", 16, nil, 0x0001),
    plaintext = ProtoField.bool("porter_trace.record_flags.plaintext", "平文の本文", 16, nil, MARK_PLAINTEXT),
    valid_fields = ProtoField.uint16("porter_trace.valid_fields", "有効な項目", base.HEX),
    packet_flags = ProtoField.uint16("porter_trace.packet_flags", "パケット種別", base.HEX),
    peer_port = ProtoField.uint16("porter_trace.peer_port", "相手のポート"),
    peer_ipv4 = ProtoField.ipv4("porter_trace.peer_ipv4", "相手の IPv4 アドレス"),
    wire_size = ProtoField.uint32("porter_trace.wire_size", "データグラムまたはフレームの長さ"),
    body_size = ProtoField.uint32("porter_trace.body_size", "元の本文の長さ"),
    body_saved_size = ProtoField.uint32("porter_trace.body_saved_size", "保存した本文の長さ"),
    service_id = ProtoField.int64("porter_trace.service_id", "サービス ID"),
    utc_sec = ProtoField.int64("porter_trace.utc_sec", "観測時刻 (UTC) の秒部"),
    utc_nsec = ProtoField.int64("porter_trace.utc_nsec", "観測時刻 (UTC) のナノ秒部"),
    monotonic_sec = ProtoField.int64("porter_trace.monotonic_sec", "観測時刻 (単調時計) の秒部"),
    monotonic_nsec = ProtoField.int64("porter_trace.monotonic_nsec", "観測時刻 (単調時計) のナノ秒部"),
    session_utc_sec = ProtoField.int64("porter_trace.session_utc_sec", "セッション開始時刻の秒部"),
    session_utc_nsec = ProtoField.int64("porter_trace.session_utc_nsec", "セッション開始時刻のナノ秒部"),
    session_id = ProtoField.uint32("porter_trace.session_id", "セッション識別子", base.HEX),
    seq_num = ProtoField.uint32("porter_trace.seq_num", "パケット通番"),
    tx_counter = ProtoField.uint64("porter_trace.tx_counter", "送出番号の下位 64 ビット"),
    member_id = ProtoField.uint32("porter_trace.member_id", "送信者のメンバー ID"),
    tx_counter_high = ProtoField.uint32("porter_trace.tx_counter_high", "送出番号の上位 32 ビット"),
    reason = ProtoField.uint8("porter_trace.reason", "集計を残した理由", base.DEC, reason_names),
    dropped_count = ProtoField.uint64("porter_trace.dropped_count", "欠落した記録の件数"),
    discarded_count = ProtoField.uint64("porter_trace.discarded_count", "捨てた記録の件数"),
    body = ProtoField.bytes("porter_trace.body", "保存した本文"),
    element_flags = ProtoField.uint16("porter_trace.element.flags", "エレメント フラグ", base.HEX),
    element_size = ProtoField.uint32("porter_trace.element.size", "エレメントのデータの長さ"),
    element_data = ProtoField.bytes("porter_trace.element.data", "エレメントのデータ"),
    message_size = ProtoField.uint32("porter_trace.message.size", "メッセージの長さ"),
    message_data = ProtoField.bytes("porter_trace.message.data", "メッセージ"),
    message_first_seq = ProtoField.uint32("porter_trace.message.first_seq", "最初の通番"),
    message_last_seq = ProtoField.uint32("porter_trace.message.last_seq", "最後の通番"),
    message_frame = ProtoField.framenum("porter_trace.message.frame", "メッセージを表示する記録"),
    message_reason = ProtoField.string("porter_trace.message.reason", "組み立てられない理由"),
}
local field_list = {}
for _, field in pairs(f) do
    table.insert(field_list, field)
end
porter_trace.fields = field_list

local e_unsupported =
    ProtoExpert.new("porter_trace.unsupported", "未対応の版または種類の記録", expert.group.UNDECODED, expert.severity.WARN)
local e_malformed =
    ProtoExpert.new("porter_trace.malformed", "記録の内容が不正", expert.group.MALFORMED, expert.severity.ERROR)
porter_trace.experts = { e_unsupported, e_malformed }

-- 記録ヘッダーの項目: { フィールド, オフセット, 長さ, 有効な項目のビット }。アドレスだけは、ネットワーク上の並びで読む。
local packet_fields = {
    { f.version, 0, 1, 0 }, { f.kind, 1, 1, 0 }, { f.header_length, 2, 2, 0 }, { f.direction, 4, 1, 0 },
    { f.service_type, 5, 1, 0 }, { f.path_index, 6, 1, 0 }, { f.result, 7, 1, 0 }, { f.record_flags, 8, 2, 0 },
    { f.valid_fields, 10, 2, 0 }, { f.packet_flags, 12, 2, VALID_PACKET_FLAGS }, { f.peer_port, 14, 2, VALID_PEER },
    { f.peer_ipv4, 16, 4, VALID_PEER }, { f.wire_size, 20, 4, 0 }, { f.body_size, 24, 4, 0 },
    { f.body_saved_size, 28, 4, 0 }, { f.service_id, 32, 8, 0 }, { f.utc_sec, 40, 8, 0 }, { f.utc_nsec, 48, 8, 0 },
    { f.monotonic_sec, 56, 8, 0 }, { f.monotonic_nsec, 64, 8, 0 }, { f.session_utc_sec, 72, 8, VALID_SESSION },
    { f.session_utc_nsec, 80, 8, VALID_SESSION }, { f.session_id, 88, 4, VALID_SESSION },
    { f.seq_num, 92, 4, VALID_SEQ_NUM }, { f.tx_counter, 96, 8, VALID_TX_COUNTER },
    { f.member_id, 104, 4, VALID_MEMBER }, { f.tx_counter_high, 108, 4, VALID_TX_COUNTER },
}
local summary_fields = {
    { f.version, 0, 1, 0 }, { f.kind, 1, 1, 0 }, { f.header_length, 2, 2, 0 }, { f.reason, 4, 1, 0 },
    { f.service_id, 8, 8, 0 }, { f.utc_sec, 16, 8, 0 }, { f.utc_nsec, 24, 8, 0 }, { f.monotonic_sec, 32, 8, 0 },
    { f.monotonic_nsec, 40, 8, 0 }, { f.dropped_count, 48, 8, 0 }, { f.discarded_count, 56, 8, 0 },
}

-- 分割したメッセージの状態。キャプチャを開き直すたびに init で空にする。
local streams = {} -- 通番の並びの鍵 -> 通番 -> { frame, elements }
local assembled = {} -- 記録の番号 -> その記録で組み立て終えたメッセージの一覧
local display_frames = {} -- 記録の番号 -> 分割の一部を含むメッセージを表示する記録の番号

function porter_trace.init()
    streams = {}
    assembled = {}
    display_frames = {}
end

local function has(value, bit)
    return value & bit ~= 0
end

local function name_of(names, value)
    return names[value] or tostring(value)
end

local function packet_type_text(flags)
    local names = {}
    for _, entry in ipairs(packet_flag_names) do
        if has(flags, entry[1]) then
            table.insert(names, entry[2])
        end
    end
    return table.concat(names, "|")
end

-- 記録ヘッダーの項目を木へ加える。有効でない項目と、記録ヘッダーの長さに含まれない項目は加えない。
local function add_header_fields(tree, buffer, table_of_fields, header_length, valid)
    for _, entry in ipairs(table_of_fields) do
        local field, offset, size, required = entry[1], entry[2], entry[3], entry[4]
        if offset + size <= header_length and (required == 0 or has(valid, required)) then
            local range = buffer(offset, size)
            if field == f.peer_ipv4 then
                tree:add(field, range)
            else
                local item = tree:add_le(field, range)
                if field == f.record_flags then
                    item:add_le(f.retransmit, range)
                    item:add_le(f.plaintext, range)
                elseif field == f.packet_flags then
                    item:append_text(" (" .. packet_type_text(range:le_uint()) .. ")")
                end
            end
        end
    end
end

-- 本文をペイロード エレメントに分ける。読めなくなった理由があれば、2 つ目の戻り値で返す。
local function parse_elements(body, original_size)
    local elements = {}
    local length = body:len()
    local offset = 0
    while offset < length do
        local cut = "ペイロード エレメントの長さが本文に合わない"
        if length < original_size then
            cut = "本文の一部だけを記録している"
        end
        if length - offset < ELEMENT_HEADER_SIZE then
            return elements, cut
        end
        local flags = body(offset, 2):uint()
        local size = body(offset + 2, 4):uint()
        if size > length - offset - ELEMENT_HEADER_SIZE then
            return elements, cut
        end
        local element = { flags = flags, size = size, offset = offset, data = "" }
        if size > 0 then
            element.data = body(offset + ELEMENT_HEADER_SIZE, size):raw()
        end
        table.insert(elements, element)
        offset = offset + ELEMENT_HEADER_SIZE + size
    end
    if length < original_size then
        return elements, "本文の一部だけを記録している"
    end
    return elements, nil
end

-- 記録が属する通番の並びの鍵を返す。N 対 1 のサーバーと GROUP の送信だけは、経路と相手のアドレスの組ごとに分ける。
local function stream_key(buffer, valid, header_length)
    local parts = { tostring(buffer(32, 8):le_int64()), tostring(buffer(4, 1)), tostring(buffer(72, 20)) }
    if has(valid, VALID_MEMBER) and header_length >= 108 then
        table.insert(parts, tostring(buffer(104, 4)))
    end
    if buffer(4, 1):uint() == DIRECTION_SEND and per_peer_service_types[buffer(5, 1):uint()] then
        table.insert(parts, tostring(buffer(6, 1)) .. "/" .. tostring(buffer(14, 6)))
    end
    return table.concat(parts, ",")
end

-- 通番 sequence の記録の index 番目のエレメントから、後ろへたどって 1 つのメッセージを集める。
-- 続きの記録がまだない場合は nil を返す。
local function collect_message(stream, sequence, index)
    local first_sequence = sequence
    local pieces = {}
    local frames = {}
    local packet = stream[sequence]
    local flags = packet.elements[index].flags
    while true do
        local element = packet.elements[index]
        if element == nil then
            sequence = (sequence + 1) & 0xFFFFFFFF
            packet = stream[sequence]
            index = 1
            if packet == nil or packet.elements[1] == nil then
                return nil
            end
            element = packet.elements[1]
        end
        if #pieces > 0 and not has(element.flags, ELEMENT_CONTINUATION) then
            return nil
        end
        table.insert(pieces, element.data)
        frames[packet.frame] = true
        if not has(element.flags, ELEMENT_MORE_FRAGMENT) then
            return {
                data = table.concat(pieces),
                compressed = has(flags, ELEMENT_COMPRESSED),
                first_sequence = first_sequence,
                last_sequence = sequence,
                frames = frames,
            }
        end
        index = index + 1
    end
end

-- 通番 sequence の記録の先頭のエレメントが続きである場合に、メッセージの先頭のエレメントまで前へたどる。
local function find_head(stream, sequence)
    while true do
        sequence = (sequence - 1) & 0xFFFFFFFF
        local packet = stream[sequence]
        if packet == nil then
            return nil
        end
        for index = #packet.elements, 1, -1 do
            if not has(packet.elements[index].flags, ELEMENT_CONTINUATION) then
                return sequence, index
            end
        end
    end
end

-- 記録を通番の並びへ加え、この記録で組み立て終えたメッセージの一覧を返す。
local function add_to_stream(key, sequence, frame, elements)
    local stream = streams[key]
    if stream == nil then
        stream = {}
        streams[key] = stream
    end
    local messages = {}
    local known = stream[sequence]
    if known ~= nil and #known.elements >= #elements then
        -- 再送、またはほかの経路の記録。分割していないメッセージだけを、この記録にも表示する。
        local own = { [sequence] = { frame = frame, elements = elements } }
        for index, element in ipairs(elements) do
            if not has(element.flags, ELEMENT_CONTINUATION | ELEMENT_MORE_FRAGMENT) then
                table.insert(messages, collect_message(own, sequence, index))
            end
        end
        return messages
    end
    stream[sequence] = { frame = frame, elements = elements }
    if #elements > 0 and has(elements[1].flags, ELEMENT_CONTINUATION) then
        local head_sequence, head_index = find_head(stream, sequence)
        if head_sequence ~= nil then
            table.insert(messages, collect_message(stream, head_sequence, head_index))
        end
    end
    for index, element in ipairs(elements) do
        if not has(element.flags, ELEMENT_CONTINUATION) then
            table.insert(messages, collect_message(stream, sequence, index))
        end
    end
    return messages
end

-- 圧縮したメッセージを展開した範囲を返す。先頭の 8 バイトの大きさと一致しない場合は nil を返す。
local function decompress(range)
    if range:len() <= COMPRESSION_SIZE_HEADER then
        return nil
    end
    local expected = range(0, COMPRESSION_SIZE_HEADER):uint64()
    if expected > UInt64(MAX_MESSAGE_SIZE) then
        return nil
    end
    -- zlib の形式で展開できない場合は、raw DEFLATE として展開される。
    -- see: https://raw.githubusercontent.com/wireshark/wireshark/release-4.4/epan/tvbuff_zlib.c
    local succeeded, expanded = pcall(function()
        return range(COMPRESSION_SIZE_HEADER):uncompress_zlib("展開したメッセージ")
    end)
    if not succeeded or expanded == nil or expanded:len() ~= expected:tonumber() then
        return nil
    end
    return expanded
end

local function add_message(tree, message)
    local data = ByteArray.new(message.data, true)
    local item = tree:add(porter_trace, "メッセージ")
    item:add(f.message_first_seq, message.first_sequence):set_generated()
    item:add(f.message_last_seq, message.last_sequence):set_generated()
    if data:len() == 0 then
        item:add(f.message_size, 0):set_generated()
        return
    end
    local range = data:tvb("メッセージ"):range()
    if message.compressed then
        range = decompress(range)
        if range == nil then
            item:add(f.message_reason, "圧縮したデータを展開できない"):set_generated()
            return
        end
    end
    item:add(f.message_size, range:len()):set_generated()
    item:add(f.message_data, range)
    item:append_text(string.format(" (%d バイト)", range:len()))
end

local function add_body(tree, buffer, pinfo, header_length, saved_size, valid)
    local original_size = buffer(24, 4):le_uint()
    local available = math.min(saved_size, buffer:len() - header_length)
    if available > 0 then
        tree:add(f.body, buffer(header_length, available))
    end
    local flags = 0
    if has(valid, VALID_PACKET_FLAGS) then
        flags = buffer(12, 2):le_uint()
    end
    if not has(flags, PACKET_FLAG_DATA) or not has(valid, VALID_SEQ_NUM) or original_size == 0
        or buffer(7, 1):uint() >= RESULT_DISCARD_BASE then
        return
    end
    if available == 0 then
        tree:add(f.message_reason, "本文を記録していない"):set_generated()
        return
    end
    if has(flags, PACKET_FLAG_ENCRYPTED) and not has(buffer(8, 2):le_uint(), MARK_PLAINTEXT) then
        tree:add(f.message_reason, "本文が暗号化した表現で記録されている"):set_generated()
        return
    end

    local body = buffer(header_length, available):tvb()
    local elements, reason = parse_elements(body, original_size)
    for _, element in ipairs(elements) do
        local size = ELEMENT_HEADER_SIZE + element.size
        local item = tree:add(porter_trace, body(element.offset, size), "ペイロード エレメント")
        item:add(f.element_flags, body(element.offset, 2))
        item:add(f.element_size, body(element.offset + 2, 4))
        if element.size > 0 then
            item:add(f.element_data, body(element.offset + ELEMENT_HEADER_SIZE, element.size))
        end
    end
    if reason ~= nil then
        tree:add(f.message_reason, reason):set_generated()
    end

    -- 記録を順に読む最初の 1 回だけ組み立て、選び直したときは結果だけを表示する。
    if not pinfo.visited then
        local key = stream_key(buffer, valid, header_length)
        local messages = add_to_stream(key, buffer(92, 4):le_uint(), pinfo.number, elements)
        assembled[pinfo.number] = messages
        for _, message in ipairs(messages) do
            for frame in pairs(message.frames) do
                display_frames[frame] = pinfo.number
            end
        end
    end
    for _, message in ipairs(assembled[pinfo.number] or {}) do
        add_message(tree, message)
    end
    local display_frame = display_frames[pinfo.number]
    if display_frame ~= nil and display_frame ~= pinfo.number then
        tree:add(f.message_frame, display_frame):set_generated()
    end
end

local function dissect_packet(tree, buffer, pinfo, header_length)
    local valid = buffer(10, 2):le_uint()
    add_header_fields(tree, buffer, packet_fields, header_length, valid)
    local info = {
        name_of(direction_names, buffer(4, 1):uint()),
        name_of(service_type_names, buffer(5, 1):uint()),
        "path=" .. buffer(6, 1):uint(),
    }
    if has(valid, VALID_PACKET_FLAGS) then
        table.insert(info, packet_type_text(buffer(12, 2):le_uint()))
    end
    if has(valid, VALID_SEQ_NUM) then
        table.insert(info, "seq=" .. buffer(92, 4):le_uint())
    end
    table.insert(info, name_of(result_names, buffer(7, 1):uint()))
    if has(buffer(8, 2):le_uint(), 0x0001) then
        table.insert(info, "[再送]")
    end
    pinfo.cols.info = table.concat(info, " ")
    add_body(tree, buffer, pinfo, header_length, buffer(28, 4):le_uint(), valid)
end

local function dissect_summary(tree, buffer, pinfo, header_length)
    add_header_fields(tree, buffer, summary_fields, header_length, 0)
    pinfo.cols.info = string.format(
        "集計 %s 欠落した記録=%s 捨てた記録=%s",
        name_of(reason_names, buffer(4, 1):uint()),
        tostring(buffer(48, 8):le_uint64()),
        tostring(buffer(56, 8):le_uint64())
    )
end

function porter_trace.dissector(buffer, pinfo, root)
    pinfo.cols.protocol = "PORTER-TRACE"
    local tree = root:add(porter_trace, buffer())
    if buffer:len() < 4 then
        tree:add_proto_expert_info(e_malformed)
        return
    end
    local version = buffer(0, 1):uint()
    local kind = buffer(1, 1):uint()
    local header_length = buffer(2, 2):le_uint()
    if version ~= FORMAT_VERSION or (kind ~= KIND_PACKET and kind ~= KIND_SUMMARY) then
        tree:add_proto_expert_info(e_unsupported)
        pinfo.cols.info = string.format("未対応の記録 (版 %d、種類 %d)", version, kind)
        return
    end
    local minimum = PACKET_HEADER_MIN_SIZE
    if kind == KIND_SUMMARY then
        minimum = SUMMARY_HEADER_MIN_SIZE
    end
    if header_length < minimum or header_length > buffer:len() then
        tree:add_proto_expert_info(e_malformed)
        pinfo.cols.info = string.format("記録ヘッダーの長さ %d が不正", header_length)
        return
    end
    if kind == KIND_PACKET then
        dissect_packet(tree, buffer, pinfo, header_length)
    else
        dissect_summary(tree, buffer, pinfo, header_length)
    end
end

DissectorTable.get("wtap_encap"):add(wtap.USER0, porter_trace)
