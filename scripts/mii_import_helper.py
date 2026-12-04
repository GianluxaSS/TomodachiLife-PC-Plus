#!/usr/bin/env python3
"""Helper CLI for TomodachiLife-recomp Launcher: decodes 3DS/Wii U Mii QR codes
(to 96-byte Ver3StoreData .ffsd) and Mii Studio codes/URLs (to 46-byte .mnms).
"""
import argparse
import json
import re
import sys
import urllib.parse
from pathlib import Path

from Crypto.Cipher import AES
from PIL import Image

QR_AES_KEY = bytes.fromhex("59FC817E6446EA6190347B20E9BDCE52")


def crc16_xmodem(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def decode_qr(img_path: Path, out_ffsd: Path) -> dict:
    try:
        import zxingcpp
    except ImportError as exc:
        raise ValueError("Modulo 'zxing-cpp' non installato (esegui: pip install zxing-cpp) per decodificare QR code Mii.") from exc
    img = Image.open(img_path).convert("RGB")
    barcodes = zxingcpp.read_barcodes(img, formats=zxingcpp.BarcodeFormat.QRCode)
    if not barcodes:
        raise ValueError("Nessun QR code Mii rilevato nell'immagine.")

    raw = None
    for bc in barcodes:
        if bc.bytes and len(bc.bytes) >= 112:
            raw = bytes(bc.bytes[:112])
            break
    if raw is None:
        raise ValueError("Il QR code non contiene un payload Mii 3DS/Wii U valido (>= 112 byte).")

    nonce = raw[:8] + b"\x00\x00\x00\x00"
    ciphertext = raw[8:96]
    tag = raw[96:112]
    cipher = AES.new(QR_AES_KEY, AES.MODE_CCM, nonce=nonce, mac_len=16)
    try:
        dec = cipher.decrypt_and_verify(ciphertext, tag)
    except ValueError as exc:
        raise ValueError(f"Decifratura AES-CCM fallita (MAC non valido): {exc}") from exc

    ver3 = dec[:12] + raw[:8] + dec[12:88]
    if len(ver3) != 96:
        raise ValueError(f"Lunghezza Ver3 inattesa: {len(ver3)} byte.")
    if crc16_xmodem(ver3) != 0:
        raise ValueError("Checksum CRC-16/XMODEM non valido nei dati decifrati del QR Mii.")

    out_ffsd.parent.mkdir(parents=True, exist_ok=True)
    out_ffsd.write_bytes(ver3)
    return {"ok": True, "format": "ver3", "size": len(ver3)}


def deobfuscate_studio(blob: bytes) -> bytes:
    if len(blob) == 46:
        return blob
    if len(blob) == 47:
        n = blob[0]
        out = bytearray(46)
        for i in range(46):
            eo = blob[i + 1]
            out[i] = ((eo - 7) & 0xFF) ^ n
            n = eo
        return bytes(out)
    raise ValueError(f"Lunghezza dati Mii Studio non valida: {len(blob)} byte (attesi 46 o 47).")


def extract_studio_hex(text_or_url: str) -> str:
    s = text_or_url.strip()
    if "data=" in s:
        parsed = urllib.parse.urlparse(s)
        qs = urllib.parse.parse_qs(parsed.query)
        if "data" in qs and qs["data"]:
            s = qs["data"][0].strip()
        else:
            m = re.search(r"data=([0-9a-fA-F]+)", s)
            if m:
                s = m.group(1)
    cleaned = re.sub(r"[^0-9a-fA-F]", "", s)
    if len(cleaned) not in (92, 94):
        raise ValueError(f"Codice hex Mii Studio non valido ({len(cleaned)} caratteri; attesi 92 o 94).")
    return cleaned


def decode_studio(text_or_url: str, out_mnms: Path) -> dict:
    hex_str = extract_studio_hex(text_or_url)
    raw = bytes.fromhex(hex_str)
    studio46 = deobfuscate_studio(raw)
    out_mnms.parent.mkdir(parents=True, exist_ok=True)
    out_mnms.write_bytes(studio46)
    return {"ok": True, "format": "studio", "size": len(studio46)}


def main() -> int:
    parser = argparse.ArgumentParser(description="Mii QR and Mii Studio decoder helper")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_qr = sub.add_parser("decode-qr")
    p_qr.add_argument("img_path", type=Path)
    p_qr.add_argument("out_ffsd", type=Path)

    p_st = sub.add_parser("decode-studio")
    p_st.add_argument("text_or_url", type=str)
    p_st.add_argument("out_mnms", type=Path)

    args = parser.parse_args()
    try:
        if args.cmd == "decode-qr":
            res = decode_qr(args.img_path, args.out_ffsd)
        else:
            res = decode_studio(args.text_or_url, args.out_mnms)
        print(json.dumps(res, ensure_ascii=False))
        return 0
    except Exception as exc:
        print(json.dumps({"ok": False, "error": str(exc)}, ensure_ascii=False))
        return 1


if __name__ == "__main__":
    sys.exit(main())
