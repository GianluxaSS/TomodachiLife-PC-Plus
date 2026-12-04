// Mii import & export for TomodachiLife-recomp Launcher:
// - ShareMii .ltd (v1..v3, including embedded or sidecar UgcFacePaint)
// - Nintendo Switch .charinfo (88 bytes, nn::mii::CharInfo)
// - 3DS / Wii U .ffsd / .cfsd (96 bytes, Ver3StoreData) & Mii QR codes (via mii_import_helper.py)
// - Mii Studio .mnms (46 bytes) / 92- or 94-char hex / studio.mii.nintendo.com URLs
// Also supports importing into Player.sav's Temp / In-Progress Mii slot (hash 0x114EFF89) and exporting residents.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace ltd {

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

inline uint32_t u32(const Bytes& b, size_t o) { uint32_t v = 0; if (o + 4 <= b.size()) memcpy(&v, b.data() + o, 4); return v; }
inline uint16_t u16le(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t u32le(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline bool read_file(const fs::path& p, Bytes& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
inline bool write_file(const fs::path& p, const Bytes& b) {
    std::error_code ec;
    if (!p.parent_path().empty()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    return f && f.write((const char*)b.data(), (std::streamsize)b.size()) && f.flush();
}

// Raw entry offset (without skipping any u32 array count) for hashes like Player.sav's 0x114EFF89.
inline size_t field_raw(const Bytes& sav, uint32_t hash) {
    if (sav.size() < 0x20 || u32(sav, 0) != 0x01020304) return 0;
    const size_t heap = u32(sav, 8);
    for (size_t o = 0x20; o + 8 <= heap && o + 8 <= sav.size(); o += 8)
        if (u32(sav, o) == hash) { const size_t at = u32(sav, o + 4); return at < sav.size() ? at : 0; }
    return 0;
}

// The payload (after its u32 count) of the array with this hash, 0 when the save has no such entry.
inline size_t field(const Bytes& sav, uint32_t hash) {
    if (sav.size() < 0x20 || u32(sav, 0) != 0x01020304) return 0;
    const size_t heap = u32(sav, 8);
    for (size_t o = 0x20; o + 8 <= heap && o + 8 <= sav.size(); o += 8)
        if (u32(sav, o) == hash) { const size_t at = u32(sav, o + 4); return at + 4 <= sav.size() ? at + 4 : 0; }
    return 0;
}

constexpr int kSlots = 70;
constexpr uint32_t kRaw = 0x881CA27A, kNames = 0x2499BFDA, kPronounce = 0x3A5EDA05, kFacePaintIndex = 0x5E32ADF4,
                   kLove = 0xDFC82223, kLevel = 0x9999B7D9, kTempCharInfo = 0x114EFF89;
constexpr uint32_t kPersonal[18] = {0x43CD364F, 0xCD8DBAF8, 0x25B48224, 0x607BA160, 0x68E1134E,                   // CharacterParam
                                    0x4913AE1A, 0x141EE086, 0x07B9D175, 0x81CF470A, 0x4D78E262, 0xFBC3FFB0,       // Voice
                                    0x236E2D73, 0xF3C3DE59, 0x660C5247,                                           // gender, pronoun, cloth style
                                    0x5D7D3F45, 0xAB8AE08B, 0x2545E583, 0x6CF484F4};                              // birthday
// Player.sav UGC.Facepaint.{Price, TextureSourceType, State, Unknown, Hash}: 71 u32 entries (70 Miis + the editor's temp slot 70)
constexpr uint32_t kPaint[5] = {0x4C9819E4, 0xDECC8954, 0x23135BC5, 0xFFC750B6, 0xA56E42EC};

inline std::string utf8(const uint8_t* p, int units) {
    std::string s;
    for (int i = 0; i < units; i++) {
        uint32_t c = p[2 * i] | p[2 * i + 1] << 8;
        if (!c) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < units) { const uint32_t lo = p[2 * i + 2] | p[2 * i + 3] << 8; c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i++; }
        if (c < 0x80) s += char(c);
        else if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
        else { s += char(0xF0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
    }
    return s;
}

inline void utf8_to_utf16le(const std::string& src, uint8_t* dst, int max_units) {
    memset(dst, 0, size_t(max_units) * 2);
    int out = 0;
    for (size_t i = 0; i < src.size() && out + 1 < max_units;) {
        uint32_t cp = (unsigned char)src[i++];
        if (cp < 0x80) {
        } else if ((cp & 0xE0) == 0xC0 && i < src.size()) {
            cp = ((cp & 0x1F) << 6) | ((unsigned char)src[i++] & 0x3F);
        } else if ((cp & 0xF0) == 0xE0 && i + 1 < src.size()) {
            cp = ((cp & 0x0F) << 12) | (((unsigned char)src[i] & 0x3F) << 6) | ((unsigned char)src[i + 1] & 0x3F);
            i += 2;
        } else if ((cp & 0xF8) == 0xF0 && i + 2 < src.size()) {
            cp = ((cp & 0x07) << 18) | (((unsigned char)src[i] & 0x3F) << 12) | (((unsigned char)src[i + 1] & 0x3F) << 6) | ((unsigned char)src[i + 2] & 0x3F);
            i += 3;
        }
        if (cp > 0xFFFF) cp = '?';
        dst[out * 2] = uint8_t(cp & 0xFF);
        dst[out * 2 + 1] = uint8_t((cp >> 8) & 0xFF);
        out++;
    }
}

inline bool slot_used(const Bytes& mii, size_t raw, int slot) {      // ShareMii: an empty record is 152, 0, 0, ... (byte sum 152)
    unsigned sum = 0;
    for (int i = 0; i < 156; i++) sum += mii[raw + 156 * slot + i];
    return sum != 152;
}

// The residents: slot and name, in slot order.
inline std::vector<std::pair<int, std::string>> residents(const fs::path& save) {
    std::vector<std::pair<int, std::string>> out;
    Bytes mii;
    if (!read_file(save / "Mii.sav", mii)) return out;
    const size_t raw = field(mii, kRaw), names = field(mii, kNames);
    if (!raw || !names || raw + 156 * kSlots > mii.size() || names + 64 * kSlots > mii.size()) return out;
    for (int s = 0; s < kSlots; s++)
        if (slot_used(mii, raw, s)) { std::string n = utf8(&mii[names + 64 * s], 32); out.push_back({s, n.empty() ? "Mii " + std::to_string(s + 1) : n}); }
    return out;
}

inline int empty_slots(const fs::path& save) {
    Bytes mii;
    if (!read_file(save / "Mii.sav", mii)) return 0;
    const size_t raw = field(mii, kRaw);
    if (!raw || raw + 156 * kSlots > mii.size()) return 0;
    int empty = 0;
    for (int s = 0; s < kSlots; s++) if (!slot_used(mii, raw, s)) empty++;
    return empty;
}

// Player.sav's Temp / In-Progress Mii slot offset (point to [u32 size=152][152B CharInfoEx]).
inline size_t temp_offset(const Bytes& player) {
    const size_t at = field_raw(player, kTempCharInfo);
    if (!at || at + 156 > player.size()) return 0;
    return u32(player, at) == 152 ? at : 0;
}

inline bool has_temp_slot(const fs::path& save) {
    Bytes player;
    return read_file(save / "Player.sav", player) && temp_offset(player) != 0;
}

inline size_t find(const Bytes& b, const uint8_t* pat, size_t n, bool last = false) {
    size_t hit = std::string::npos;
    for (size_t i = 0; i + n <= b.size(); i++) if (!memcmp(&b[i], pat, n)) { hit = i; if (!last) break; }
    return hit;
}

// Preview summary for Launcher UI rendering
struct MiiPreview {
    std::string name;
    std::string source_format;
    int gender = 0;
    int height = 64;
    int build = 64;
    int faceline_type = 0;
    int faceline_color = 0;
    int hair_type = 0;
    int hair_color = 8;
    int eye_type = 0;
    int eye_color = 8;
    int mouth_type = 23;
    int glass_type = 0;
    int glass_color = 8;
    int beard_type = 0;
    int mustache_type = 0;
    int mole_enable = 0;
    bool has_facepaint = false;
};

struct RGB { float r, g, b; };

inline RGB skin_rgb(int fc) {
    static const RGB kSkin[10] = {
        {0.99f, 0.85f, 0.75f}, {0.96f, 0.78f, 0.62f}, {0.91f, 0.66f, 0.45f}, {0.79f, 0.52f, 0.34f},
        {0.58f, 0.36f, 0.22f}, {0.42f, 0.24f, 0.14f}, {0.99f, 0.90f, 0.85f}, {0.95f, 0.75f, 0.72f},
        {0.76f, 0.72f, 0.85f}, {0.65f, 0.80f, 0.72f}
    };
    return (fc >= 0 && fc < 10) ? kSkin[fc] : kSkin[0];
}

inline RGB common_color_rgb(int id) {
    switch (id) {
    case 0: return {0.20f, 0.20f, 0.22f};
    case 1: return {0.32f, 0.18f, 0.10f};
    case 2: return {0.58f, 0.16f, 0.12f};
    case 3: return {0.68f, 0.35f, 0.16f};
    case 4: return {0.42f, 0.42f, 0.46f};
    case 5: return {0.36f, 0.27f, 0.18f};
    case 6: return {0.65f, 0.52f, 0.28f};
    case 7: return {0.88f, 0.74f, 0.36f};
    case 8: return {0.10f, 0.10f, 0.12f};
    case 9: return {0.42f, 0.44f, 0.48f};
    case 10: return {0.28f, 0.44f, 0.62f};
    case 11: return {0.22f, 0.48f, 0.30f};
    case 12: return {0.20f, 0.58f, 0.78f};
    case 13: return {0.45f, 0.66f, 0.28f};
    case 14: return {0.50f, 0.28f, 0.14f};
    case 15: return {0.75f, 0.20f, 0.18f};
    case 16: return {0.20f, 0.38f, 0.72f};
    case 17: return {0.86f, 0.70f, 0.22f};
    case 18: return {0.92f, 0.92f, 0.95f};
    case 19: return {0.82f, 0.40f, 0.32f};
    case 20: return {0.74f, 0.24f, 0.26f};
    case 21: return {0.88f, 0.48f, 0.56f};
    case 22: return {0.58f, 0.30f, 0.40f};
    case 23: return {0.78f, 0.52f, 0.42f};
    default: return id >= 90 ? RGB{0.92f, 0.92f, 0.95f} : RGB{0.35f, 0.42f, 0.55f};
    }
}

inline MiiPreview preview_from_ex(const uint8_t* ex, const std::string& fallback_name, const std::string& fmt, bool facepaint) {
    MiiPreview p;
    p.name = utf8(ex + 0x10, 11);
    if (p.name.empty()) p.name = fallback_name;
    p.source_format = fmt;
    p.gender = ex[0x27];
    p.height = ex[0x28];
    p.build = ex[0x29];
    p.faceline_type = ex[0x2C];
    p.faceline_color = ex[0x2D];
    p.hair_type = u16le(ex + 0x44);
    p.hair_color = ex[0x46];
    p.eye_type = ex[0x4E];
    p.eye_color = ex[0x4F];
    p.mouth_type = ex[0x7E];
    p.glass_type = ex[0x8D];
    p.glass_color = ex[0x8E];
    p.beard_type = ex[0x84];
    p.mustache_type = ex[0x88];
    p.mole_enable = (ex[0x2B] & 0x80) ? 1 : 0;
    p.has_facepaint = facepaint;
    return p;
}

// Convert Nintendo Switch MiiCharInfo (88 bytes = 0x58) -> Tomodachi Life CharInfoEx (152 bytes = 0x98).
inline void charinfo_to_ex(const uint8_t ci[88], uint8_t ex[152]) {
    memset(ex, 0, 152);
    memcpy(ex + 0x00, ci + 0x00, 16);        // CreateId / UUIDv4
    memcpy(ex + 0x10, ci + 0x10, 22);        // Nickname UTF-16LE (11 units)
    ex[0x26] = ci[0x26];                     // fontRegion
    ex[0x27] = ci[0x28];                     // gender
    ex[0x28] = ci[0x29];                     // height
    ex[0x29] = ci[0x2A];                     // build
    ex[0x2A] = ci[0x2C];                     // regionMove
    ex[0x2B] = ci[0x53] ? 0x80 : 0x00;       // faceFlags (bit 7 = moleHigh)
    ex[0x2C] = ci[0x2D];                     // facelineType
    ex[0x2D] = ci[0x2E];                     // facelineColor
    ex[0x2E] = ci[0x2F];                     // wrinkleLowerType
    if (ci[0x2F]) { ex[0x2F] = 4; ex[0x30] = 3; ex[0x31] = 2; ex[0x32] = 12; }
    ex[0x38] = ci[0x30];                     // makeup0
    if (ci[0x30]) { ex[0x3A] = 4; ex[0x3B] = 3; ex[0x3C] = 2; ex[0x3D] = 12; }
    const uint16_t htype = ci[0x31];
    ex[0x44] = uint8_t(htype & 0xFF);
    ex[0x45] = uint8_t((htype >> 8) & 0xFF);
    ex[0x46] = ci[0x32];                     // hairColor0
    ex[0x47] = ci[0x32];                     // hairColor1
    ex[0x48] = ci[0x31];                     // hairTypeFront
    ex[0x49] = ci[0x31];                     // hairTypeBack
    ex[0x4A] = ci[0x33] ? 0x01 : 0x00;       // hairStyle flip
    ex[0x4B] = 0; ex[0x4C] = 4; ex[0x4D] = 12;
    ex[0x4E] = ci[0x34]; ex[0x4F] = ci[0x35]; ex[0x50] = ci[0x36]; ex[0x51] = ci[0x37];
    ex[0x52] = ci[0x38]; ex[0x53] = ci[0x39]; ex[0x54] = ci[0x3A];
    ex[0x74] = ci[0x3B]; ex[0x75] = ci[0x3C]; ex[0x76] = ci[0x3D]; ex[0x77] = ci[0x3E];
    ex[0x78] = ci[0x3F]; ex[0x79] = ci[0x40]; ex[0x7A] = ci[0x41];
    ex[0x7B] = ci[0x42]; ex[0x7C] = ci[0x43]; ex[0x7D] = ci[0x44];
    ex[0x7E] = ci[0x45]; ex[0x7F] = ci[0x46]; ex[0x80] = ci[0x47]; ex[0x81] = ci[0x48];
    ex[0x82] = 4; ex[0x83] = ci[0x49];
    ex[0x84] = ci[0x4B]; ex[0x85] = ci[0x4A]; // beard
    ex[0x88] = ci[0x4C]; ex[0x89] = ci[0x4A]; ex[0x8A] = ci[0x4D]; ex[0x8B] = 3; ex[0x8C] = ci[0x4E];
    ex[0x8D] = ci[0x4F]; ex[0x8E] = ci[0x50]; ex[0x8F] = ci[0x51]; ex[0x90] = 3; ex[0x91] = ci[0x52];
    ex[0x94] = ci[0x54]; ex[0x95] = ci[0x55]; ex[0x96] = ci[0x56];
    ex[0x97] = 45;
}

// Convert Tomodachi Life CharInfoEx (152 bytes) -> Switch MiiCharInfo (88 bytes).
inline void ex_to_charinfo(const uint8_t ex[152], uint8_t ci[88]) {
    memset(ci, 0, 88);
    memcpy(ci + 0x00, ex + 0x00, 16);
    memcpy(ci + 0x10, ex + 0x10, 22);
    ci[0x26] = ex[0x26];
    ci[0x28] = ex[0x27];
    ci[0x29] = ex[0x28];
    ci[0x2A] = ex[0x29];
    ci[0x2C] = ex[0x2A];
    ci[0x2D] = ex[0x2C];
    ci[0x2E] = ex[0x2D];
    ci[0x2F] = ex[0x2E];
    ci[0x30] = ex[0x38];
    const uint16_t ht = u16le(ex + 0x44);
    ci[0x31] = uint8_t(ht > 131 ? ex[0x48] : ht);
    ci[0x32] = ex[0x46];
    ci[0x33] = (ex[0x4A] & 1) ? 1 : 0;
    ci[0x34] = ex[0x4E]; ci[0x35] = ex[0x4F]; ci[0x36] = ex[0x50]; ci[0x37] = ex[0x51];
    ci[0x38] = ex[0x52]; ci[0x39] = ex[0x53]; ci[0x3A] = ex[0x54];
    ci[0x3B] = ex[0x74]; ci[0x3C] = ex[0x75]; ci[0x3D] = ex[0x76]; ci[0x3E] = ex[0x77];
    ci[0x3F] = ex[0x78]; ci[0x40] = ex[0x79]; ci[0x41] = ex[0x7A];
    ci[0x42] = ex[0x7B]; ci[0x43] = ex[0x7C]; ci[0x44] = ex[0x7D];
    ci[0x45] = ex[0x7E]; ci[0x46] = ex[0x7F]; ci[0x47] = ex[0x80]; ci[0x48] = ex[0x81];
    ci[0x49] = ex[0x83];
    ci[0x4A] = ex[0x85]; ci[0x4B] = ex[0x84];
    ci[0x4C] = ex[0x88]; ci[0x4D] = ex[0x8A]; ci[0x4E] = ex[0x8C];
    ci[0x4F] = ex[0x8D]; ci[0x50] = ex[0x8E]; ci[0x51] = ex[0x8F]; ci[0x52] = ex[0x91];
    ci[0x53] = (ex[0x2B] & 0x80) ? 1 : 0;
    ci[0x54] = ex[0x94]; ci[0x55] = ex[0x95]; ci[0x56] = ex[0x96];
}

// Convert 3DS/Wii U Ver3StoreData (96 bytes) -> Switch MiiCharInfo (88 bytes) using Suyu/raw_data.cpp Ver3 color tables.
inline void ver3_to_charinfo(const uint8_t v3[96], uint8_t ci[88]) {
    memset(ci, 0, 88);
    // Deterministic UUIDv4 derived from Ver3 avatar/system ID bytes
    for (int i = 0; i < 16; i++) ci[i] = v3[0x08 + (i % 16)] ^ uint8_t(i * 37 + 0x5A);
    ci[6] = uint8_t((ci[6] & 0x0F) | 0x40);
    ci[8] = uint8_t((ci[8] & 0x3F) | 0x80);

    memcpy(ci + 0x10, v3 + 0x1A, 20);        // Nickname (10 UTF-16LE chars)
    ci[0x10 + 20] = 0; ci[0x10 + 21] = 0;

    static const uint8_t kVer3Hair[8] = {8, 1, 2, 3, 4, 5, 6, 7};
    static const uint8_t kVer3Eye[8] = {8, 9, 10, 11, 12, 13, 8, 8};
    static const uint8_t kVer3Mouth[8] = {19, 20, 21, 22, 23, 19, 19, 19};
    static const uint8_t kVer3Glass[8] = {8, 14, 15, 16, 17, 18, 8, 8};

    const uint16_t d1 = u16le(v3 + 0x18);
    ci[0x26] = uint8_t((v3[0x01] >> 6) & 3); // charset -> font_region
    ci[0x27] = uint8_t((d1 >> 10) & 15);     // favorite_color
    ci[0x28] = uint8_t(d1 & 1);              // gender
    ci[0x29] = v3[0x2E];                     // height
    ci[0x2A] = v3[0x2F];                     // build

    ci[0x2D] = uint8_t((v3[0x30] >> 1) & 15);// face_type
    ci[0x2E] = uint8_t((v3[0x30] >> 5) & 7); // face_color
    ci[0x2F] = uint8_t(v3[0x31] & 15);       // face_wrinkles
    ci[0x30] = uint8_t((v3[0x31] >> 4) & 15);// face_makeup
    ci[0x31] = v3[0x32];                     // hair_type
    ci[0x32] = kVer3Hair[v3[0x33] & 7];      // hair_color
    ci[0x33] = uint8_t((v3[0x33] >> 3) & 1); // hair_flip

    const uint32_t eye = u32le(v3 + 0x34);
    ci[0x34] = uint8_t(eye & 63);
    ci[0x35] = kVer3Eye[(eye >> 6) & 7];
    ci[0x36] = uint8_t((eye >> 9) & 7);
    ci[0x37] = uint8_t((eye >> 13) & 7);
    ci[0x38] = uint8_t((eye >> 16) & 31);
    ci[0x39] = uint8_t((eye >> 21) & 15);
    ci[0x3A] = uint8_t((eye >> 25) & 31);

    const uint32_t brow = u32le(v3 + 0x38);
    ci[0x3B] = uint8_t(brow & 31);
    ci[0x3C] = kVer3Hair[(brow >> 5) & 7];
    ci[0x3D] = uint8_t((brow >> 8) & 15);
    ci[0x3E] = uint8_t((brow >> 12) & 7);
    ci[0x3F] = uint8_t((brow >> 16) & 15);
    ci[0x40] = uint8_t((brow >> 21) & 15);
    ci[0x41] = uint8_t((brow >> 25) & 31);

    const uint16_t nose = u16le(v3 + 0x3C);
    ci[0x42] = uint8_t(nose & 31);
    ci[0x43] = uint8_t((nose >> 5) & 15);
    ci[0x44] = uint8_t((nose >> 9) & 31);

    const uint16_t mouth = u16le(v3 + 0x3E);
    const uint16_t mouth2 = u16le(v3 + 0x40);
    ci[0x45] = uint8_t(mouth & 63);
    ci[0x46] = kVer3Mouth[(mouth >> 6) & 7];
    ci[0x47] = uint8_t((mouth >> 9) & 15);
    ci[0x48] = uint8_t((mouth >> 13) & 7);
    ci[0x49] = uint8_t(mouth2 & 31);

    const uint16_t beard = u16le(v3 + 0x42);
    ci[0x4A] = kVer3Hair[(beard >> 3) & 7];
    ci[0x4B] = uint8_t(beard & 7);
    ci[0x4C] = uint8_t((mouth2 >> 5) & 7);
    ci[0x4D] = uint8_t((beard >> 6) & 15);
    ci[0x4E] = uint8_t((beard >> 10) & 31);

    const uint16_t glass = u16le(v3 + 0x44);
    ci[0x4F] = uint8_t(glass & 15);
    ci[0x50] = kVer3Glass[(glass >> 4) & 7];
    ci[0x51] = uint8_t((glass >> 7) & 15);
    ci[0x52] = uint8_t((glass >> 11) & 15);

    const uint16_t mole = u16le(v3 + 0x46);
    ci[0x53] = uint8_t(mole & 1);
    ci[0x54] = uint8_t((mole >> 1) & 15);
    ci[0x55] = uint8_t((mole >> 5) & 31);
    ci[0x56] = uint8_t((mole >> 10) & 31);
}

// Convert Mii Studio 46-byte record -> Switch MiiCharInfo (88 bytes) matching HEYimHeroic/Mii2Studio.
inline void studio_to_charinfo(const uint8_t st[46], uint8_t ci[88], const std::string& fallback_name) {
    memset(ci, 0, 88);
    uint64_t h = 0xcbf29ce484222325ull;
    for (int i = 0; i < 46; i++) { h ^= st[i]; h *= 0x100000001b3ull; }
    for (int i = 0; i < 8; i++) ci[i] = uint8_t((h >> (i * 8)) & 0xFF);
    for (int i = 0; i < 8; i++) ci[8 + i] = st[i * 5];
    ci[6] = uint8_t((ci[6] & 0x0F) | 0x40);
    ci[8] = uint8_t((ci[8] & 0x3F) | 0x80);
    utf8_to_utf16le(fallback_name.empty() ? "Mii Studio" : fallback_name, ci + 0x10, 11);

    ci[0x4A] = st[0];   // facial_hair_color
    ci[0x4B] = st[1];   // beard_goatee
    ci[0x2A] = st[2];   // body_weight
    ci[0x37] = st[3];   // eye_stretch
    ci[0x35] = st[4];   // eye_color
    ci[0x38] = st[5];   // eye_rotation
    ci[0x36] = st[6];   // eye_size
    ci[0x34] = st[7];   // eye_type
    ci[0x39] = st[8];   // eye_horizontal
    ci[0x3A] = st[9];   // eye_vertical
    ci[0x3E] = st[10];  // eyebrow_stretch
    ci[0x3C] = st[11];  // eyebrow_color
    ci[0x3F] = st[12];  // eyebrow_rotation
    ci[0x3D] = st[13];  // eyebrow_size
    ci[0x3B] = st[14];  // eyebrow_type
    ci[0x40] = st[15];  // eyebrow_horizontal
    ci[0x41] = st[16];  // eyebrow_vertical
    ci[0x2E] = st[17];  // face_color
    ci[0x30] = st[18];  // face_makeup
    ci[0x2D] = st[19];  // face_type
    ci[0x2F] = st[20];  // face_wrinkles
    ci[0x27] = st[21];  // favorite_color
    ci[0x28] = st[22];  // gender
    ci[0x50] = st[23];  // glasses_color
    ci[0x51] = st[24];  // glasses_size
    ci[0x4F] = st[25];  // glasses_type
    ci[0x52] = st[26];  // glasses_vertical
    ci[0x32] = st[27];  // hair_color
    ci[0x33] = st[28];  // hair_flip
    ci[0x31] = st[29];  // hair_type
    ci[0x29] = st[30];  // body_height
    ci[0x54] = st[31];  // mole_size
    ci[0x53] = st[32];  // mole_enable
    ci[0x55] = st[33];  // mole_horizontal
    ci[0x56] = st[34];  // mole_vertical
    ci[0x48] = st[35];  // mouth_stretch
    ci[0x46] = st[36];  // mouth_color
    ci[0x47] = st[37];  // mouth_size
    ci[0x45] = st[38];  // mouth_type
    ci[0x49] = st[39];  // mouth_vertical
    ci[0x4D] = st[40];  // beard_size
    ci[0x4C] = st[41];  // beard_mustache
    ci[0x4E] = st[42];  // beard_vertical
    ci[0x43] = st[43];  // nose_size
    ci[0x42] = st[44];  // nose_type
    ci[0x44] = st[45];  // nose_vertical
}

// A .ltd brought to version 3 (ShareMii's conversion of versions 1 and 2), or "" + error.
inline std::string load(const fs::path& p, Bytes& m) {
    if (!read_file(p, m) || m.empty()) return "File vuoto o illeggibile.";
    if (m[0] < 1 || m[0] > 3) return "File .ltd non valido (versioni supportate 1-3).";
    if (m[0] < 3) {
        m.erase(m.begin() + 4);
        if (m[0] == 2 && m.size() > 427) {
            static const uint8_t a3[3] = {0xA3, 0xA3, 0xA3};
            m.insert(m.begin() + 427, 0);
            const size_t c = find(m, a3, 3), u = find(m, a3, 3, true);
            if (c != std::string::npos && u != std::string::npos) {
                m.insert(m.begin() + c + 3, 0xA3);
                for (int k = 1; k < 4 && u + k < m.size(); k++) m[u + k] = 0xA4;
                m.insert(m.begin() + u + 3, 0xA4);
            }
        }
    }
    if (m.size() < 160 || (m[0] >= 2 && m.size() < 427)) return "File .ltd troncato o danneggiato.";
    return "";
}
inline std::string name_of(const Bytes& m) {
    if (m.size() >= 160) {
        if (m[0] >= 2 && m.size() >= 296) {
            std::string n = utf8(&m[232], 32);
            if (!n.empty()) return n;
        }
        return utf8(&m[8 + 0x10], 11);
    }
    return "";
}

// Builds a v1 .ltd container (160B: [1,0,0,0][u32 size=152][CharInfoEx 152B]) from 152-byte CharInfoEx.
inline Bytes make_v1_from_ex(const uint8_t ex[152]) {
    Bytes m(160, 0);
    m[0] = 1;
    const uint32_t sz = 152;
    memcpy(&m[4], &sz, 4);
    memcpy(&m[8], ex, 152);
    return m;
}

inline bool decode_studio_hex_string(const std::string& input, uint8_t out46[46]) {
    std::string s = input;
    const size_t dp = s.find("data=");
    if (dp != std::string::npos) s = s.substr(dp + 5);
    std::string hex;
    hex.reserve(s.size());
    for (char ch : s) {
        if (ch == '&' || ch == '#') break;
        if (std::isxdigit((unsigned char)ch)) hex += ch;
    }
    if (hex.size() != 92 && hex.size() != 94) return false;
    Bytes raw(hex.size() / 2);
    for (size_t i = 0; i < raw.size(); i++)
        raw[i] = (uint8_t)std::strtoul(hex.substr(i * 2, 2).c_str(), nullptr, 16);
    if (raw.size() == 46) { memcpy(out46, raw.data(), 46); return true; }
    uint8_t n = raw[0];
    for (int i = 0; i < 46; i++) {
        const uint8_t eo = raw[i + 1];
        out46[i] = uint8_t(((eo - 7) & 0xFF) ^ n);
        n = eo;
    }
    return true;
}

inline std::string load_studio_text(const std::string& text, Bytes& m, MiiPreview& preview, const std::string& fallback_name = "Mii Studio") {
    uint8_t st[46];
    if (!decode_studio_hex_string(text, st))
        return "Codice o URL Mii Studio non valido (attesi 92/94 caratteri esadecimali o URL studio.mii.nintendo.com).";
    uint8_t ci[88], ex[152];
    studio_to_charinfo(st, ci, fallback_name);
    charinfo_to_ex(ci, ex);
    m = make_v1_from_ex(ex);
    preview = preview_from_ex(ex, fallback_name, "Mii Studio", false);
    return "";
}

inline bool run_hidden_helper(const fs::path& exe, const std::wstring& args, std::string& out) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE r_pipe = nullptr, w_pipe = nullptr;
    if (!CreatePipe(&r_pipe, &w_pipe, &sa, 0)) return false;
    SetHandleInformation(r_pipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = w_pipe;
    si.hStdError = w_pipe;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
    const BOOL ok = CreateProcessW(exe.wstring().c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(w_pipe);
    if (!ok) { CloseHandle(r_pipe); return false; }
    char buf[512];
    DWORD rd = 0;
    while (ReadFile(r_pipe, buf, sizeof buf, &rd, nullptr) && rd > 0) out.append(buf, rd);
    CloseHandle(r_pipe);
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0;
}

// Unified loader for .ltd, .charinfo (88B), .ffsd/.cfsd (96B), .mnms (46B), .txt (Studio hex/URL), and Mii QR PNG/JPG/BMP/WEBP.
inline std::string load_any(const fs::path& file, Bytes& m, MiiPreview& preview, const fs::path& python_exe, const fs::path& helper_py) {
    std::string ext = file.extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });

    if (ext == ".ltd") {
        const std::string err = load(file, m);
        if (!err.empty()) return err;
        const bool fp = (m[1] == 1 && m[2] == 1) || (std::ifstream(fs::path(file).concat(".canvas.zs")).good());
        preview = preview_from_ex(&m[8], file.stem().u8string(), "ShareMii .ltd", fp);
        if (m[0] >= 2 && m.size() >= 296) {
            const std::string n = utf8(&m[232], 32);
            if (!n.empty()) preview.name = n;
        }
        return "";
    }
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".webp") {
        if (!fs::is_regular_file(python_exe) || !fs::is_regular_file(helper_py))
            return "Helper QR non trovato (deps\\python\\python.exe o scripts\\mii_import_helper.py).";
        wchar_t tmp_dir[MAX_PATH], tmp_file[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp_dir);
        GetTempFileNameW(tmp_dir, L"mii", 0, tmp_file);
        const fs::path ffsd = fs::path(tmp_file);
        std::string out;
        const std::wstring args = L"\"" + helper_py.wstring() + L"\" decode-qr \"" + file.wstring() + L"\" \"" + ffsd.wstring() + L"\"";
        const bool ok = run_hidden_helper(python_exe, args, out);
        Bytes v3;
        const bool read_ok = ok && read_file(ffsd, v3) && v3.size() == 96;
        std::error_code ec;
        fs::remove(ffsd, ec);
        if (!read_ok) {
            const size_t ep = out.find("\"error\"");
            if (ep != std::string::npos) {
                const size_t q1 = out.find('"', out.find(':', ep) + 1);
                const size_t q2 = q1 != std::string::npos ? out.find('"', q1 + 1) : std::string::npos;
                if (q1 != std::string::npos && q2 != std::string::npos) return out.substr(q1 + 1, q2 - q1 - 1);
            }
            return "Impossibile decodificare il QR code Mii.";
        }
        uint8_t ci[88], ex[152];
        ver3_to_charinfo(v3.data(), ci);
        charinfo_to_ex(ci, ex);
        m = make_v1_from_ex(ex);
        preview = preview_from_ex(ex, file.stem().u8string(), "QR 3DS/Wii U", false);
        return "";
    }

    Bytes raw;
    if (!read_file(file, raw) || raw.empty()) return "File Mii vuoto o illeggibile.";
    if (ext == ".txt") {
        return load_studio_text(std::string((const char*)raw.data(), raw.size()), m, preview, file.stem().u8string());
    }
    if (ext == ".charinfo" || raw.size() == 88) {
        if (raw.size() != 88) return "Il file .charinfo deve essere esattamente di 88 byte.";
        uint8_t ex[152];
        charinfo_to_ex(raw.data(), ex);
        m = make_v1_from_ex(ex);
        preview = preview_from_ex(ex, file.stem().u8string(), "Switch .charinfo", false);
        return "";
    }
    if (ext == ".ffsd" || ext == ".cfsd" || raw.size() == 96) {
        if (raw.size() != 96) return "Il file .ffsd/.cfsd deve essere esattamente di 96 byte.";
        uint8_t ci[88], ex[152];
        ver3_to_charinfo(raw.data(), ci);
        charinfo_to_ex(ci, ex);
        m = make_v1_from_ex(ex);
        preview = preview_from_ex(ex, file.stem().u8string(), "3DS/Wii U .ffsd", false);
        return "";
    }
    if (ext == ".mnms" || raw.size() == 46) {
        if (raw.size() != 46) return "Il file Mii Studio (.mnms) deve essere di 46 byte.";
        uint8_t ci[88], ex[152];
        studio_to_charinfo(raw.data(), ci, file.stem().u8string());
        charinfo_to_ex(ci, ex);
        m = make_v1_from_ex(ex);
        preview = preview_from_ex(ex, file.stem().u8string(), "Mii Studio (.mnms)", false);
        return "";
    }
    return "Formato Mii non riconosciuto (.ltd, .charinfo, .ffsd, .mnms, .txt o QR PNG/JPG).";
}

// Imports the Mii container m (version 1..3) over resident slot in save folder.
inline std::string import(const fs::path& save, int slot, Bytes m, const fs::path& ltd_path, bool update_name_v1 = true) {
    Bytes mii, player;
    if (!read_file(save / "Mii.sav", mii) || !read_file(save / "Player.sav", player)) return "Nessun salvataggio trovato (Mii.sav, Player.sav).";
    const size_t raw = field(mii, kRaw), names = field(mii, kNames), pron = field(mii, kPronounce), fpi = field(mii, kFacePaintIndex),
                 love = field(mii, kLove), level = field(mii, kLevel);
    size_t pers[18], paint[5];
    bool ok = raw && names && pron && fpi && love && level;
    for (int i = 0; i < 18; i++) ok = ok && (pers[i] = field(mii, kPersonal[i])) != 0;
    for (int i = 0; i < 5; i++) ok = ok && (paint[i] = field(player, kPaint[i])) != 0;
    if (!ok || raw + 156 * kSlots > mii.size()) return "Layout del salvataggio non compatibile.";
    if (slot < 0 || slot >= kSlots || !slot_used(mii, raw, slot)) return "Nessun Mii presente in quello slot.";
    if (m.size() < 160) return "Dati Mii incompleti.";

    static const uint8_t A3[4] = {0xA3, 0xA3, 0xA3, 0xA3}, A4[4] = {0xA4, 0xA4, 0xA4, 0xA4};
    int paint_kind = 0;      // 1: in the file, 2: beside it
    Bytes canvas, tex;
    if (m[1] == 1 && m[2] == 1) {
        const size_t c = find(m, A3, 4), u = find(m, A4, 4, true);
        if (c == std::string::npos || u == std::string::npos || u < c + 4) return "Dati face paint del file .ltd danneggiati.";
        canvas.assign(m.begin() + c + 4, m.begin() + u);
        tex.assign(m.begin() + u + 4, m.end());
        paint_kind = 1;
    } else if (!ltd_path.empty() && read_file(fs::path(ltd_path).concat(".canvas.zs"), canvas) && read_file(fs::path(ltd_path).concat(".ugctex.zs"), tex))
        paint_kind = 2;
    if (paint_kind) m[47] = 1;
    memcpy(&mii[raw + 156 * slot], &m[4], 156);

    int id = mii[fpi + 4 * slot];
    const auto set_paint = [&](int k, uint32_t v) { memcpy(&player[paint[k] + 4 * id], &v, 4); };
    if (paint_kind) {
        if (id == 255) {      // first unused facepaint slot 0..69
            bool used[256] = {};
            for (int s = 0; s < kSlots; s++) used[mii[fpi + 4 * s]] = true;
            id = 0;
            while (id < kSlots && used[id]) id++;
            if (id == kSlots) return "Tutti gli slot face paint sono occupati.";
        }
        const uint32_t v = (uint32_t)id;
        memcpy(&mii[fpi + 4 * slot], &v, 4);
        set_paint(0, 0x000001F4); set_paint(1, 0x56934941); set_paint(2, 0x1D7FADF4); set_paint(3, 0x00008000); set_paint(4, (uint32_t)id | 0x00080000);
        char file[64];
        snprintf(file, sizeof file, "UgcFacePaint%03d", id);
        std::error_code e;
        fs::create_directories(save / "Ugc", e);
        if (!write_file(save / "Ugc" / (std::string(file) + ".canvas.zs"), canvas) || !write_file(save / "Ugc" / (std::string(file) + ".ugctex.zs"), tex))
            return "Impossibile scrivere il face paint nella cartella Ugc.";
    } else if (id != 255) {
        memset(&mii[fpi + 4 * slot], 0xFF, 4);
        set_paint(0, 0); set_paint(1, 0xB6EEDE09); set_paint(2, 0xAFFF8AA5); set_paint(3, 0); set_paint(4, 0);
    }

    if (m[0] >= 2) {
        for (int i = 0; i < 18; i++) memcpy(&mii[pers[i] + 4 * slot], &m[160 + 4 * i], 4);
        memcpy(&mii[names + 64 * slot], &m[232], 64);
        memcpy(&mii[pron + 128 * slot], &m[296], 128);
        if (mii[level + 4 * slot] < 2)
            for (int k = 0; k < 3; k++) {
                const int bit = slot * 3 + k;
                uint8_t& byte = mii[love + bit / 8];
                byte = m[424 + k] ? byte | (1 << (bit % 8)) : byte & ~(1 << (bit % 8));
            }
    } else if (update_name_v1) {
        const std::string n = utf8(&m[8 + 0x10], 11);
        if (!n.empty()) {
            memset(&mii[names + 64 * slot], 0, 64);
            memcpy(&mii[names + 64 * slot], &m[8 + 0x10], 22);
        }
    }
    if (!write_file(save / "Mii.sav", mii) || !write_file(save / "Player.sav", player)) return "Impossibile scrivere Mii.sav / Player.sav.";
    return "";
}

// Safely injects the Mii into Player.sav's Temp / In-Progress Mii slot (hash 0x114EFF89) without touching residents.
inline std::string import_temp(const fs::path& save, Bytes m, const fs::path& ltd_path = {}) {
    Bytes player;
    if (!read_file(save / "Player.sav", player)) return "Impossibile leggere Player.sav.";
    const size_t t_off = temp_offset(player);
    if (!t_off) return "Slot temporaneo Mii (0x114EFF89) non presente in Player.sav.";
    if (m.size() < 160) return "Dati Mii incompleti.";

    size_t paint[5];
    bool has_paint = true;
    for (int i = 0; i < 5; i++) has_paint = has_paint && (paint[i] = field(player, kPaint[i])) != 0;

    static const uint8_t A3[4] = {0xA3, 0xA3, 0xA3, 0xA3}, A4[4] = {0xA4, 0xA4, 0xA4, 0xA4};
    Bytes canvas, tex;
    int paint_kind = 0;
    if (m[1] == 1 && m[2] == 1) {
        const size_t c = find(m, A3, 4), u = find(m, A4, 4, true);
        if (c != std::string::npos && u != std::string::npos && u >= c + 4) {
            canvas.assign(m.begin() + c + 4, m.begin() + u);
            tex.assign(m.begin() + u + 4, m.end());
            paint_kind = 1;
        }
    } else if (!ltd_path.empty() && read_file(fs::path(ltd_path).concat(".canvas.zs"), canvas) && read_file(fs::path(ltd_path).concat(".ugctex.zs"), tex))
        paint_kind = 2;

    if (has_paint && paint[0] + 4 * 71 <= player.size()) {
        const auto set_paint = [&](int k, uint32_t v) { memcpy(&player[paint[k] + 4 * 70], &v, 4); };
        if (paint_kind) {
            m[47] = 1;
            set_paint(0, 0x000001F4); set_paint(1, 0x56934941); set_paint(2, 0x1D7FADF4); set_paint(3, 0x00008000); set_paint(4, 70u | 0x00080000);
            std::error_code e;
            fs::create_directories(save / "Ugc", e);
            if (!write_file(save / "Ugc" / "UgcFacePaint070.canvas.zs", canvas) || !write_file(save / "Ugc" / "UgcFacePaint070.ugctex.zs", tex))
                return "Impossibile scrivere UgcFacePaint070 per lo slot temporaneo.";
        } else {
            set_paint(0, 0); set_paint(1, 0xB6EEDE09); set_paint(2, 0xAFFF8AA5); set_paint(3, 0); set_paint(4, 0);
        }
    }
    memcpy(&player[t_off], &m[4], 156);
    if (!write_file(save / "Player.sav", player)) return "Impossibile scrivere Player.sav.";
    return "";
}

// Exports an occupied resident slot as a full ShareMii .ltd v3 file.
inline std::string export_ltd(const fs::path& save, int slot, const fs::path& out_path) {
    Bytes mii;
    if (!read_file(save / "Mii.sav", mii)) return "Mii.sav non trovato.";
    const size_t raw = field(mii, kRaw), names = field(mii, kNames), pron = field(mii, kPronounce), fpi = field(mii, kFacePaintIndex),
                 love = field(mii, kLove);
    size_t pers[18];
    bool ok = raw && names && pron && fpi && love;
    for (int i = 0; i < 18; i++) ok = ok && (pers[i] = field(mii, kPersonal[i])) != 0;
    if (!ok || raw + 156 * kSlots > mii.size()) return "Layout Mii.sav non valido.";
    if (slot < 0 || slot >= kSlots || !slot_used(mii, raw, slot)) return "Slot Mii vuoto o non valido.";

    Bytes out(427, 0);
    out[0] = 3;
    memcpy(&out[4], &mii[raw + 156 * slot], 156);
    for (int i = 0; i < 18; i++) memcpy(&out[160 + 4 * i], &mii[pers[i] + 4 * slot], 4);
    memcpy(&out[232], &mii[names + 64 * slot], 64);
    memcpy(&out[296], &mii[pron + 128 * slot], 128);
    for (int k = 0; k < 3; k++) {
        const int bit = slot * 3 + k;
        out[424 + k] = (mii[love + bit / 8] >> (bit % 8)) & 1;
    }

    const int fp_id = mii[fpi + 4 * slot];
    if (fp_id != 255) {
        char base[64];
        snprintf(base, sizeof base, "UgcFacePaint%03d", fp_id);
        Bytes canvas, tex;
        if (read_file(save / "Ugc" / (std::string(base) + ".canvas.zs"), canvas) &&
            read_file(save / "Ugc" / (std::string(base) + ".ugctex.zs"), tex)) {
            out[1] = 1;
            out[2] = 1;
            const uint8_t A3[4] = {0xA3, 0xA3, 0xA3, 0xA3}, A4[4] = {0xA4, 0xA4, 0xA4, 0xA4};
            out.insert(out.end(), A3, A3 + 4);
            out.insert(out.end(), canvas.begin(), canvas.end());
            out.insert(out.end(), A4, A4 + 4);
            out.insert(out.end(), tex.begin(), tex.end());
        }
    }
    return write_file(out_path, out) ? "" : "Impossibile scrivere il file .ltd.";
}

// Exports an occupied resident slot as an 88-byte Nintendo Switch .charinfo file.
inline std::string export_charinfo(const fs::path& save, int slot, const fs::path& out_path) {
    Bytes mii;
    if (!read_file(save / "Mii.sav", mii)) return "Mii.sav non trovato.";
    const size_t raw = field(mii, kRaw);
    if (!raw || raw + 156 * kSlots > mii.size()) return "Layout Mii.sav non valido.";
    if (slot < 0 || slot >= kSlots || !slot_used(mii, raw, slot)) return "Slot Mii vuoto o non valido.";
    Bytes ci(88, 0);
    ex_to_charinfo(&mii[raw + 156 * slot + 4], ci.data());
    return write_file(out_path, ci) ? "" : "Impossibile scrivere il file .charinfo.";
}

}  // namespace ltd
