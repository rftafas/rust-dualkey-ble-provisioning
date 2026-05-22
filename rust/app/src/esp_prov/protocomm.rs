//! Minimal protocomm handlers for BLE provisioning.
//!
//! Covers two endpoints after the sec1 handshake:
//!   • prov-config  (0xFF52) – WiFiConfigPayload   (wifi_config.proto)
//!   • prov-scan    (0xFF50) – WiFiScanPayload      (wifi_scan.proto)
//!
//! Both endpoints exchange AES-256-CTR-encrypted protobuf.  The caller is
//! responsible for decrypting incoming Write data and for encrypting the
//! returned response slice before storing it in the characteristic buffer.
//! This module works only with plaintext bytes.

use super::CachedAp;

// ─── WiFiConfigPayload ───────────────────────────────────────────────────────

/// Max SSID and passphrase length we accept (NVS and typical WiFi).
const MAX_SSID: usize = 32;
const MAX_PASS: usize = 64;

/// WiFiConfigMsgType enum values (wifi_config.proto).
const CFG_CMD_GET_STATUS: u64 = 0;
const CFG_CMD_SET_CONFIG: u64 = 2;
const CFG_CMD_APPLY_CONFIG: u64 = 4;

/// Result of handling a prov-config write.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ProvConfigResult {
    /// Nothing actionable yet (set_config stored, unrecognised msg, etc.).
    Ok,
    /// CmdApplyConfig received; pending_ssid / pending_pass hold the credentials.
    ApplyConfig,
    /// CmdGetStatus received; caller should build and return GetStatus response.
    GetStatus,
}

/// Handle a **plaintext** write to the prov-config characteristic.
pub fn handle_prov_config_write(
    data: &[u8],
    pending_ssid: &mut heapless::String<MAX_SSID>,
    pending_pass: &mut heapless::String<MAX_PASS>,
    resp_buf: &mut [u8],
) -> (ProvConfigResult, usize) {
    let mut i = 0;
    let msg = parse_msg_type(data, &mut i);

    match msg {
        CFG_CMD_GET_STATUS => {
            let n = encode_resp_get_status(resp_buf, false);
            (ProvConfigResult::GetStatus, n)
        }
        CFG_CMD_SET_CONFIG => {
            parse_cmd_set_config(data, pending_ssid, pending_pass);
            if super::BLE_PROV_DEBUG {
                log::info!("BLE prov config: SetConfig ssid=\"{}\" pass_len={}", pending_ssid.as_str(), pending_pass.len());
            }
            let n = encode_resp_set_config(resp_buf);
            (ProvConfigResult::Ok, n)
        }
        CFG_CMD_APPLY_CONFIG => {
            let n = encode_resp_apply_config(resp_buf);
            (ProvConfigResult::ApplyConfig, n)
        }
        other => {
            log::warn!("BLE prov config: unknown msg_type={}", other);
            (ProvConfigResult::Ok, 0)
        }
    }
}

/// Encode RespGetStatus.
pub fn encode_resp_get_status(buf: &mut [u8], connected: bool) -> usize {
    let sta = if connected { 0u8 } else { 2u8 };
    // msg=1 (TypeRespGetStatus), status=0 (Success outer), resp_get_status=field11{status=0,sta_state}
    const HEADER: [u8; 4] = [0x08, 0x01, 0x10, 0x00]; // msg + outer status
    let payload: [u8; 4] = [0x08, 0x00, 0x10, sta];
    let total = HEADER.len() + 2 + payload.len(); // header + tag+len + payload
    if buf.len() < total {
        return 0;
    }
    let mut pos = 0;
    buf[pos..pos + HEADER.len()].copy_from_slice(&HEADER);
    pos += HEADER.len();
    buf[pos] = 0x5a; // field 11, wire 2
    pos += 1;
    buf[pos] = payload.len() as u8;
    pos += 1;
    buf[pos..pos + payload.len()].copy_from_slice(&payload);
    pos += payload.len();
    pos
}

fn encode_resp_set_config(buf: &mut [u8]) -> usize {
    // msg=3 (TypeRespSetConfig), status=0 (Success), resp_set_config=field13{status=0}
    const RESP: [u8; 8] = [0x08, 0x03, 0x10, 0x00, 0x6a, 0x02, 0x08, 0x00];
    let n = RESP.len().min(buf.len());
    buf[..n].copy_from_slice(&RESP[..n]);
    n
}

fn encode_resp_apply_config(buf: &mut [u8]) -> usize {
    // msg=5 (TypeRespApplyConfig), status=0 (Success), resp_apply_config=field15{status=0}
    const RESP: [u8; 8] = [0x08, 0x05, 0x10, 0x00, 0x7a, 0x02, 0x08, 0x00];
    let n = RESP.len().min(buf.len());
    buf[..n].copy_from_slice(&RESP[..n]);
    n
}

// ─── WiFiScanPayload ─────────────────────────────────────────────────────────

/// WiFiScanMsgType enum values (wifi_scan.proto).
const SCAN_CMD_START: u64 = 0;
const SCAN_CMD_STATUS: u64 = 2;
const SCAN_CMD_RESULT: u64 = 4;

/// Result of handling a prov-scan write.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ProvScanResult {
    Ok,
    Unknown,
}

/// Handle a **plaintext** write to the prov-scan characteristic.
///
/// `aps[..ap_count]` holds the cached scan results from `cache_scan_results`.
pub fn handle_prov_scan_write(
    data: &[u8],
    resp_buf: &mut [u8],
    aps: &[CachedAp],
    ap_count: usize,
) -> (ProvScanResult, usize) {
    let mut i = 0;
    let msg = parse_msg_type(data, &mut i);

    match msg {
        SCAN_CMD_START => {
            if super::BLE_PROV_DEBUG { log::info!("BLE prov scan: ScanStart (cached {})", ap_count); }
            let n = encode_resp_scan_start(resp_buf);
            (ProvScanResult::Ok, n)
        }
        SCAN_CMD_STATUS => {
            if super::BLE_PROV_DEBUG { log::info!("BLE prov scan: ScanStatus count={}", ap_count); }
            let n = encode_resp_scan_status(resp_buf, ap_count);
            (ProvScanResult::Ok, n)
        }
        SCAN_CMD_RESULT => {
            let (start_index, count) = parse_cmd_scan_result(data);
            if super::BLE_PROV_DEBUG { log::info!("BLE prov scan: ScanResult start={} count={} (have {})", start_index, count, ap_count); }
            let n = encode_resp_scan_result(resp_buf, aps, ap_count, start_index, count);
            (ProvScanResult::Ok, n)
        }
        other => {
            log::warn!("BLE prov scan: unknown msg_type={}", other);
            (ProvScanResult::Unknown, 0)
        }
    }
}

fn encode_resp_scan_start(buf: &mut [u8]) -> usize {
    // msg=1 (TypeRespScanStart), status=0 (Success), resp_scan_start=field11{} (empty)
    const RESP: [u8; 6] = [0x08, 0x01, 0x10, 0x00, 0x5a, 0x00];
    let n = RESP.len().min(buf.len());
    buf[..n].copy_from_slice(&RESP[..n]);
    n
}

fn encode_resp_scan_status(buf: &mut [u8], ap_count: usize) -> usize {
    // msg=3 (TypeRespScanStatus), status=0 (Success)
    // resp_scan_status = field 13 { scan_finished=true (field1 varint 1), result_count (field2 varint) }
    let mut pos = 0;
    if buf.len() < 16 { return 0; }
    buf[pos] = 0x08; pos += 1; // field 1 (msg)
    buf[pos] = 0x03; pos += 1; // varint 3
    buf[pos] = 0x10; pos += 1; // field 2 (status)
    buf[pos] = 0x00; pos += 1; // varint 0 (Success)

    // Build inner message in a temp buffer
    let mut inner = [0u8; 12];
    let mut ip = 0;
    inner[ip] = 0x08; ip += 1; // field 1 (scan_finished)
    inner[ip] = 0x01; ip += 1; // varint 1 (true)
    inner[ip] = 0x10; ip += 1; // field 2 (result_count)
    ip += write_varint(ap_count as u64, &mut inner[ip..]);

    buf[pos] = 0x6a; pos += 1; // field 13, wire 2
    pos += write_varint(ip as u64, &mut buf[pos..]);
    buf[pos..pos + ip].copy_from_slice(&inner[..ip]);
    pos += ip;
    pos
}

/// Encode RespScanResult with entries from `aps[start_index..start_index+count]`.
fn encode_resp_scan_result(
    buf: &mut [u8],
    aps: &[CachedAp],
    ap_count: usize,
    start_index: usize,
    count: usize,
) -> usize {
    let end = (start_index + count).min(ap_count).min(aps.len());
    let start = start_index.min(end);

    // Build the inner RespScanResult message (repeated WiFiScanResult entries field 1)
    let mut inner = [0u8; 480];
    let mut ip = 0;
    for ap in &aps[start..end] {
        // Encode one WiFiScanResult into a temp
        let mut entry = [0u8; 64];
        let mut ep = 0;

        // ssid (field 1, bytes)
        entry[ep] = 0x0a; ep += 1;
        ep += write_varint(ap.ssid_len as u64, &mut entry[ep..]);
        let sl = ap.ssid_len as usize;
        entry[ep..ep + sl].copy_from_slice(&ap.ssid[..sl]);
        ep += sl;

        // channel (field 2, varint)
        entry[ep] = 0x10; ep += 1;
        ep += write_varint(ap.channel as u64, &mut entry[ep..]);

        // rssi (field 3, int32 = varint; negative → sign-extend to u64)
        entry[ep] = 0x18; ep += 1;
        let rssi_u64 = ap.rssi as i64 as u64;
        ep += write_varint(rssi_u64, &mut entry[ep..]);

        // bssid (field 4, bytes, 6 bytes)
        entry[ep] = 0x22; ep += 1;
        entry[ep] = 0x06; ep += 1;
        entry[ep..ep + 6].copy_from_slice(&ap.bssid);
        ep += 6;

        // auth (field 5, varint)
        if ap.auth != 0 {
            entry[ep] = 0x28; ep += 1;
            ep += write_varint(ap.auth as u64, &mut entry[ep..]);
        }

        // Wrap in field 1 (entries), wire 2 (length-delimited)
        if ip + 2 + ep < inner.len() {
            inner[ip] = 0x0a; ip += 1; // field 1, wire 2
            ip += write_varint(ep as u64, &mut inner[ip..]);
            inner[ip..ip + ep].copy_from_slice(&entry[..ep]);
            ip += ep;
        }
    }

    // Now wrap in WiFiScanPayload: msg=5, status=0, field 15 (resp_scan_result)
    let mut pos = 0;
    if buf.len() < 6 + ip { return 0; }
    buf[pos] = 0x08; pos += 1; // field 1 (msg)
    buf[pos] = 0x05; pos += 1; // varint 5
    buf[pos] = 0x10; pos += 1; // field 2 (status)
    buf[pos] = 0x00; pos += 1; // varint 0 (Success)

    buf[pos] = 0x7a; pos += 1; // field 15, wire 2
    pos += write_varint(ip as u64, &mut buf[pos..]);
    buf[pos..pos + ip].copy_from_slice(&inner[..ip]);
    pos += ip;
    pos
}

/// Parse CmdScanResult → (start_index, count).
fn parse_cmd_scan_result(data: &[u8]) -> (usize, usize) {
    let mut i = 0;
    let mut start_index: usize = 0;
    let mut count: usize = 4; // default
    while i < data.len() {
        let tag = match read_varint(data, &mut i) {
            Some(t) => t,
            None => break,
        };
        if tag == 0 { break; }
        let field = tag >> 3;
        let wire = tag & 7;
        match (field, wire) {
            (1, 0) => {
                // msg_type — skip (we already know it)
                let _ = read_varint(data, &mut i);
            }
            (14, 2) => {
                // cmd_scan_result (field 14, embedded message)
                let len = read_varint(data, &mut i).unwrap_or(0) as usize;
                let end = (i + len).min(data.len());
                let inner = &data[i..end];
                i = end;
                let mut j = 0;
                while j < inner.len() {
                    let itag = match read_varint(inner, &mut j) {
                        Some(t) => t,
                        None => break,
                    };
                    if itag == 0 { break; }
                    let ifield = itag >> 3;
                    let iwire = itag & 7;
                    if iwire == 0 {
                        let val = read_varint(inner, &mut j).unwrap_or(0) as usize;
                        if ifield == 1 { start_index = val; }
                        if ifield == 2 { count = val; }
                    } else {
                        break;
                    }
                }
            }
            (_, 0) => { let _ = read_varint(data, &mut i); }
            (_, 2) => {
                let len = read_varint(data, &mut i).unwrap_or(0) as usize;
                i = (i + len).min(data.len());
            }
            _ => break,
        }
    }
    (start_index, count)
}

// ─── Protobuf helpers ────────────────────────────────────────────────────────

fn parse_msg_type(data: &[u8], i: &mut usize) -> u64 {
    while *i < data.len() {
        let tag = match read_varint(data, i) {
            Some(t) => t,
            None => break,
        };
        if tag == 0 {
            break;
        }
        let field = tag >> 3;
        let wire = tag & 7;
        match (field, wire) {
            (1, 0) => return read_varint(data, i).unwrap_or(0xFF),
            (_, 0) => {
                let _ = read_varint(data, i);
            }
            (_, 2) => {
                let len = read_varint(data, i).unwrap_or(0) as usize;
                *i = (*i + len).min(data.len());
            }
            _ => break,
        }
    }
    // Field 1 absent → protobuf default = 0 (CmdScanStart / CmdGetStatus).
    0
}

fn parse_cmd_set_config(
    data: &[u8],
    ssid: &mut heapless::String<MAX_SSID>,
    pass: &mut heapless::String<MAX_PASS>,
) {
    let mut i = 0;
    while i < data.len() {
        let tag = match read_varint(data, &mut i) {
            Some(t) => t,
            None => break,
        };
        if tag == 0 { break; }
        let field = tag >> 3;
        let wire = tag & 7;
        match (field, wire) {
            (12, 2) => {
                let len = read_varint(data, &mut i).unwrap_or(0) as usize;
                let end = (i + len).min(data.len());
                parse_ssid_pass(&data[i..end], ssid, pass);
                i = end;
            }
            (_, 0) => { let _ = read_varint(data, &mut i); }
            (_, 2) => {
                let len = read_varint(data, &mut i).unwrap_or(0) as usize;
                i = (i + len).min(data.len());
            }
            _ => break,
        }
    }
}

fn parse_ssid_pass(
    payload: &[u8],
    ssid: &mut heapless::String<MAX_SSID>,
    pass: &mut heapless::String<MAX_PASS>,
) {
    let mut i = 0;
    while i < payload.len() {
        let tag = match read_varint(payload, &mut i) {
            Some(t) => t,
            None => break,
        };
        if tag == 0 { break; }
        let field = tag >> 3;
        let wire = tag & 7;
        if wire != 2 { break; }
        let len = match read_varint(payload, &mut i) {
            Some(l) => l as usize,
            None => break,
        };
        if i + len > payload.len() { break; }
        let slice = &payload[i..i + len];
        i += len;
        match field {
            1 => set_str_from_utf8(ssid, slice),
            2 => set_str_from_utf8(pass, slice),
            _ => {}
        }
    }
}

fn set_str_from_utf8<const N: usize>(s: &mut heapless::String<N>, slice: &[u8]) {
    s.clear();
    let valid = core::str::from_utf8(slice).unwrap_or("");
    for c in valid.chars() {
        if s.push(c).is_err() {
            break;
        }
    }
}

fn read_varint(data: &[u8], i: &mut usize) -> Option<u64> {
    let mut v: u64 = 0;
    let mut shift = 0u32;
    while *i < data.len() {
        let b = data[*i];
        *i += 1;
        v |= u64::from(b & 0x7F) << shift;
        if b & 0x80 == 0 {
            return Some(v);
        }
        shift += 7;
        if shift >= 64 {
            return None;
        }
    }
    None
}

/// Write a varint into `buf`, returning number of bytes written.
fn write_varint(mut val: u64, buf: &mut [u8]) -> usize {
    let mut pos = 0;
    loop {
        if pos >= buf.len() { break; }
        let mut byte = (val & 0x7F) as u8;
        val >>= 7;
        if val != 0 {
            byte |= 0x80;
        }
        buf[pos] = byte;
        pos += 1;
        if val == 0 { break; }
    }
    pos
}
