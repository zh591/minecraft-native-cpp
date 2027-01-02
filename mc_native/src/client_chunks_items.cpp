#include "client.hpp"

// ------------------------------------------------------------------ NBT / JSON text helpers
void nbt_skip(Reader& r, int t, int depth) {
    if (depth > 64) { r.ok = false; return; }
    switch (t) {
        case 1: r.skip(1); break;
        case 2: r.skip(2); break;
        case 3: r.skip(4); break;
        case 4: r.skip(8); break;
        case 5: r.skip(4); break;
        case 6: r.skip(8); break;
        case 7: { int n = r.i32(); if (n > 0) r.skip(n); break; }
        case 8: { int n = r.u16(); r.skip(n); break; }
        case 9: { int et = r.u8(); int n = r.i32(); for (int i = 0; i < n && r.ok; i++) nbt_skip(r, et, depth + 1); break; }
        case 10: {
            while (r.ok) { int tt = r.u8(); if (tt == 0) break; int nl = r.u16(); r.skip(nl); nbt_skip(r, tt, depth + 1); }
            break;
        }
        case 11: { int n = r.i32(); if (n > 0) r.skip((size_t)n * 4); break; }
        case 12: { int n = r.i32(); if (n > 0) r.skip((size_t)n * 8); break; }
        default: r.ok = false;
    }
}

std::string nbt_string_payload(Reader& r) {
    int n = r.u16();
    if (r.o + n > r.n) { r.ok = false; return ""; }
    std::string s((const char*)r.p + r.o, n);
    r.o += n;
    return s;
}

std::string format_component_args(const std::string& pat, const std::vector<std::string>& a) {
    std::string out;
    size_t next_idx = 0;
    for (size_t i = 0; i < pat.size(); i++) {
        if (pat[i] != '%' || i + 1 >= pat.size()) {
            out.push_back(pat[i]);
            continue;
        }
        if (pat[i + 1] == '%') {
            out.push_back('%');
            i++;
            continue;
        }
        if (pat[i + 1] == 's') {
            if (next_idx < a.size()) out += a[next_idx];
            next_idx++;
            i++;
            continue;
        }
        size_t j = i + 1;
        while (j < pat.size() && pat[j] >= '0' && pat[j] <= '9') j++;
        if (j > i + 1 && j + 1 < pat.size() && pat[j] == '$' && pat[j + 1] == 's') {
            size_t idx = (size_t)std::atoi(pat.substr(i + 1, j - (i + 1)).c_str());
            if (idx >= 1 && idx - 1 < a.size()) out += a[idx - 1];
            i = j + 1;
            continue;
        }
        out.push_back(pat[i]);
    }
    return out;
}

std::string translate_key(const std::string& key, const std::vector<std::string>& a, const std::string& fallback) {
    static std::unordered_map<std::string, std::string> s_zh_map;
    static bool s_zh_loaded = false;
    if (!s_zh_loaded) {
        s_zh_loaded = true;
        std::vector<std::string> lines;
        if (read_text_lines_asset("mc_native/data/zh_cn.tsv", lines)) {
            s_zh_map.reserve(lines.size());
            for (const std::string& ln : lines) {
                size_t tab = ln.find('\t');
                if (tab != std::string::npos && tab > 0) {
                    s_zh_map.emplace(ln.substr(0, tab), ln.substr(tab + 1));
                }
            }
        }
    }
    auto it = s_zh_map.find(key);
    if (it != s_zh_map.end()) return format_component_args(it->second, a);
    auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string(); };
    if (key == "chat.type.text") return "<" + arg(0) + "> " + arg(1);
    if (key == "chat.type.announcement") return "[" + arg(0) + "] " + arg(1);
    if (key == "chat.type.emote") return "* " + arg(0) + " " + arg(1);
    if (key == "multiplayer.player.joined") return arg(0) + " joined the game";
    if (key == "multiplayer.player.left") return arg(0) + " left the game";
    if (!fallback.empty()) return format_component_args(fallback, a);
    if (key.find("%s") != std::string::npos || key.find("$s") != std::string::npos) {
        return format_component_args(key, a);
    }
    std::string s = key;
    for (auto& x : a) if (!x.empty()) s += " " + x;
    return s;
}

std::string map_component_color(const std::string& color) {
    if (color.empty()) return "";
    if (color == "black") return "\xC2\xA7" "0";
    if (color == "dark_blue") return "\xC2\xA7" "1";
    if (color == "dark_green") return "\xC2\xA7" "2";
    if (color == "dark_aqua") return "\xC2\xA7" "3";
    if (color == "dark_red") return "\xC2\xA7" "4";
    if (color == "dark_purple") return "\xC2\xA7" "5";
    if (color == "gold") return "\xC2\xA7" "6";
    if (color == "gray") return "\xC2\xA7" "7";
    if (color == "dark_gray") return "\xC2\xA7" "8";
    if (color == "blue") return "\xC2\xA7" "9";
    if (color == "green") return "\xC2\xA7" "a";
    if (color == "aqua") return "\xC2\xA7" "b";
    if (color == "red") return "\xC2\xA7" "c";
    if (color == "light_purple") return "\xC2\xA7" "d";
    if (color == "yellow") return "\xC2\xA7" "e";
    if (color == "white") return "\xC2\xA7" "f";
    if (color.size() == 7 && color[0] == '#') {
        bool valid_hex = true;
        for (int i = 1; i < 7; i++) {
            char c = color[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
                valid_hex = false;
                break;
            }
        }
        if (valid_hex) return "\xC2\xA7" + color;
    }
    return "";
}

std::string nbt_scalar_text(Reader& r, int t) {
    switch (t) {
        case 1: return std::to_string((int)(int8_t)r.u8());
        case 2: return std::to_string((int)(int16_t)r.u16());
        case 3: return std::to_string(r.i32());
        case 4: return std::to_string((long long)r.u64());
        case 5: { float v = r.f32(); std::string s = std::to_string(v); return s; }
        case 6: { double v = r.f64(); std::string s = std::to_string(v); return s; }
        default: nbt_skip(r, t); return "";
    }
}

std::string nbt_component(Reader& r, int t, const std::string& inherited_color, int depth) {
    if (depth > 64) { r.ok = false; return ""; }
    if (t == 8) return nbt_string_payload(r);
    if (t == 9) {   // list of components
        int et = r.u8(); int n = r.i32(); std::string out;
        if (et == 0 || n <= 0) return out;
        for (int i = 0; i < n && r.ok; i++) out += nbt_component(r, et, inherited_color, depth + 1);
        return out;
    }
    if (t >= 1 && t <= 6) return nbt_scalar_text(r, t);
    if (t != 10) { nbt_skip(r, t, depth + 1); return ""; }

    std::string text, translate, fallback, color, wrapped;
    struct SubSpan { size_t off; size_t end; int tt; };
    std::vector<SubSpan> with_spans, extra_spans, wrapped_spans;

    while (r.ok) {
        int tt = r.u8(); if (tt == 0) break;
        std::string name = nbt_string_payload(r);
        if (name.empty()) {
            // Minecraft 1.21.5+ / 26.2 wraps heterogeneous list elements in { "": <value> }
            size_t so = r.o;
            nbt_skip(r, tt, depth + 1);
            if (r.ok) wrapped_spans.push_back({so, r.o, tt});
        } else if (name == "text") {
            if (tt == 8) text = nbt_string_payload(r);
            else if (tt >= 1 && tt <= 6) text = nbt_scalar_text(r, tt);
            else nbt_skip(r, tt, depth + 1);
        } else if (name == "color" && tt == 8) {
            color = nbt_string_payload(r);
        } else if (name == "translate" && tt == 8) {
            translate = nbt_string_payload(r);
        } else if (name == "fallback" && tt == 8) {
            fallback = nbt_string_payload(r);
        } else if (name == "with") {
            size_t so = r.o;
            nbt_skip(r, tt, depth + 1);
            if (r.ok) with_spans.push_back({so, r.o, tt});
        } else if (name == "extra") {
            size_t so = r.o;
            nbt_skip(r, tt, depth + 1);
            if (r.ok) extra_spans.push_back({so, r.o, tt});
        } else {
            nbt_skip(r, tt, depth + 1);
        }
    }

    std::string prefix = map_component_color(color);
    std::string active_color = !prefix.empty() ? prefix : inherited_color;

    std::vector<std::string> with;
    for (const auto& sp : with_spans) {
        Reader sub(r.p, sp.end);
        sub.o = sp.off;
        if (sp.tt == 9) {
            int et = sub.u8(); int n = sub.i32();
            if (et != 0 && n > 0) {
                for (int i = 0; i < n && sub.ok; i++) with.push_back(nbt_component(sub, et, active_color, depth + 1));
            }
        } else {
            with.push_back(nbt_component(sub, sp.tt, active_color, depth + 1));
        }
    }

    for (const auto& sp : wrapped_spans) {
        Reader sub(r.p, sp.end);
        sub.o = sp.off;
        wrapped += nbt_component(sub, sp.tt, active_color, depth + 1);
    }

    std::string extra;
    for (const auto& sp : extra_spans) {
        Reader sub(r.p, sp.end);
        sub.o = sp.off;
        extra += nbt_component(sub, sp.tt, active_color, depth + 1);
    }

    std::string body = !translate.empty()
        ? translate_key(translate, with, fallback)
        : (!text.empty() ? text : wrapped);
    if (body.empty() && extra.empty()) return "";
    if (!prefix.empty()) {
        std::string reset = inherited_color.empty() ? std::string("\xC2\xA7r") : inherited_color;
        return prefix + body + extra + reset;
    }
    return body + extra;
}

std::string read_nbt_text(Reader& r) {
    if (r.left() == 0 || !r.ok) return "";
    size_t saved_o = r.o;
    int t = r.u8();
    if (t == 0) return "";
    if (t >= 1 && t <= 12) {
        if (mc_proto::active().nbt_root_is_named && t == 10) {
            uint16_t nl = r.u16();
            r.skip(nl);
        }
        std::string res = nbt_component(r, t);
        if (r.ok) return res;
    }
    // Fallback: try reading as varint-prefixed string (JSON or raw text)
    r.o = saved_o;
    r.ok = true;
    int len = r.varint();
    if (r.ok && len > 0 && r.left() >= (size_t)len) {
        std::string s((const char*)r.p + r.o, len);
        r.skip(len);
        return s;
    }
    return "";
}

std::string read_text_component(Reader& r) {
    if (!mc_proto::active().text_component_is_nbt) {
        return unwrap_json_text(r.str());
    }
    return read_nbt_text(r);
}

void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

std::string parse_json_str_at(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '"') return "";
    i++;
    std::string out;
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return out;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            if (e == '"' || e == '\\' || e == '/') out.push_back(e);
            else if (e == 'n') out.push_back('\n');
            else if (e == 'r') {}
            else if (e == 't') out.push_back('\t');
            else if (e == 'u' && i + 4 <= s.size()) {
                uint32_t cp = 0;
                for (int k = 0; k < 4; k++) {
                    char h = s[i + k];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (uint32_t)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (uint32_t)(10 + h - 'a');
                    else if (h >= 'A' && h <= 'F') cp |= (uint32_t)(10 + h - 'A');
                }
                i += 4;
                append_utf8_cp(out, cp);
            } else {
                out.push_back(e);
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

void skip_json_ws(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
}

void skip_json_value(const std::string& s, size_t& i) {
    skip_json_ws(s, i);
    if (i >= s.size()) return;
    if (s[i] == '"') { parse_json_str_at(s, i); return; }
    if (s[i] == '{' || s[i] == '[') {
        char open_ch = s[i], close_ch = (open_ch == '{') ? '}' : ']';
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') parse_json_str_at(s, i);
            else if (s[i] == open_ch) { depth++; i++; }
            else if (s[i] == close_ch) { i++; if (--depth <= 0) break; }
            else i++;
        }
        return;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']') i++;
}

std::string parse_json_component(const std::string& s, size_t& i, const std::string& inherited_color) {
    skip_json_ws(s, i);
    if (i >= s.size()) return "";
    if (s[i] == '"') return parse_json_str_at(s, i);
    if (s[i] == '[') {
        i++;
        std::string out;
        std::string first_col = inherited_color;
        bool first = true;
        while (i < s.size()) {
            skip_json_ws(s, i);
            if (i < s.size() && s[i] == ']') { i++; break; }
            if (i < s.size() && s[i] == ',') { i++; continue; }
            std::string part = parse_json_component(s, i, first ? inherited_color : first_col);
            out += part;
            first = false;
        }
        return out;
    }
    if (s[i] != '{') { skip_json_value(s, i); return ""; }
    i++;
    std::string text, translate, fallback, color, extra, prefix;
    std::vector<std::string> with_args;
    while (i < s.size()) {
        skip_json_ws(s, i);
        if (i < s.size() && s[i] == '}') { i++; break; }
        if (i < s.size() && s[i] == ',') { i++; continue; }
        if (i >= s.size() || s[i] != '"') { i++; continue; }
        std::string key = parse_json_str_at(s, i);
        skip_json_ws(s, i);
        if (i < s.size() && s[i] == ':') i++;
        skip_json_ws(s, i);
        if (key == "text") {
            if (i < s.size() && s[i] == '"') text = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "translate") {
            if (i < s.size() && s[i] == '"') translate = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "fallback") {
            if (i < s.size() && s[i] == '"') fallback = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "color") {
            if (i < s.size() && s[i] == '"') color = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "extra") {
            extra = parse_json_component(s, i, color.empty() ? inherited_color : map_component_color(color));
        } else if (key == "with" && i < s.size() && s[i] == '[') {
            i++;
            while (i < s.size()) {
                skip_json_ws(s, i);
                if (i < s.size() && s[i] == ']') { i++; break; }
                if (i < s.size() && s[i] == ',') { i++; continue; }
                with_args.push_back(parse_json_component(s, i, inherited_color));
            }
        } else {
            skip_json_value(s, i);
        }
    }
    prefix = map_component_color(color);
    std::string body = !translate.empty() ? translate_key(translate, with_args, fallback) : text;
    if (body.empty() && extra.empty()) return "";
    if (!prefix.empty()) {
        std::string reset = inherited_color.empty() ? std::string("\xC2\xA7r") : inherited_color;
        return prefix + body + extra + reset;
    }
    return body + extra;
}

std::string unwrap_json_text(const std::string& raw) {
    if (raw.empty()) return raw;
    size_t i = 0;
    skip_json_ws(raw, i);
    if (i < raw.size() && (raw[i] == '{' || raw[i] == '"' || raw[i] == '[')) {
        return parse_json_component(raw, i);
    }
    return raw;
}

void parse_sign_text_compound(Reader& r, SignTextSide& side) {
    while (r.ok) {
        int tt = r.u8();
        if (tt == 0 || !r.ok) break;
        std::string k = nbt_string_payload(r);
        if (k == "messages" && tt == 9) {
            int et = r.u8();
            int n = r.i32();
            if (n < 0 || !r.ok) { r.ok = false; break; }
            for (int i = 0; i < n && r.ok; i++) {
                std::string line = unwrap_json_text(nbt_component(r, et));
                if (i < 4) side.lines[i] = line;
            }
        } else if (k == "color" && tt == 8) {
            side.color = nbt_string_payload(r);
        } else if (k == "has_glowing_text" && tt == 1) {
            side.glowing = (r.u8() != 0);
        } else {
            nbt_skip(r, tt);
        }
    }
}

void parse_sign_nbt(Reader& r, SignData& out) {
    if (mc_proto::active().nbt_root_is_named) {
        uint16_t nl = r.u16();
        r.skip(nl);
    }
    while (r.ok) {
        int tt = r.u8();
        if (tt == 0 || !r.ok) break;
        std::string k = nbt_string_payload(r);
        if (k == "front_text" && tt == 10) {
            parse_sign_text_compound(r, out.front);
        } else if (k == "back_text" && tt == 10) {
            parse_sign_text_compound(r, out.back);
        } else if ((k == "Text1" || k == "Text2" || k == "Text3" || k == "Text4") && (tt == 8 || tt == 10 || tt == 9)) {
            int idx = k[4] - '1';
            if (idx >= 0 && idx < 4) out.front.lines[idx] = unwrap_json_text(nbt_component(r, tt));
            else nbt_skip(r, tt);
        } else if (k == "Color" && tt == 8) {
            out.front.color = nbt_string_payload(r);
        } else if (k == "GlowingText" && tt == 1) {
            out.front.glowing = (r.u8() != 0);
        } else {
            nbt_skip(r, tt);
        }
    }
}

// ------------------------------------------------------------------ chunk decoding
bool NetClient::read_container(Reader& r, int entries, int directMin, int indirectMax, std::vector<uint16_t>* out) {
    (void)directMin;
    if (!r.ok || r.left() == 0) return false;
    int bits = r.u8();
    if (!r.ok) return false;
    const bool has_data_len = mc_proto::active().paletted_container_has_data_len;
    if (bits == 0) {
        int v = r.varint();
        if (has_data_len) (void)r.varint(); // <=1.21.4 trailing dataArray length (0)
        if (out) std::fill(out->begin(), out->end(), (uint16_t)v);
        return r.ok;
    }

    std::vector<int> pal;
    bool indirect = (bits <= indirectMax);
    if (indirect) {
        int n = r.varint();
        if (!r.ok || n < 0 || n > 4096) { r.ok = false; return false; }
        pal.resize(n);
        for (int i = 0; i < n; i++) pal[i] = r.varint();
        if (!r.ok) return false;
    }

    int per = 64 / bits;
    if (per <= 0) per = 1;
    int longs = (entries + per - 1) / per;
    if (has_data_len) {
        int data_longs = r.varint();
        if (!r.ok || data_longs < 0 || data_longs > 4096) { r.ok = false; return false; }
        longs = data_longs;
    }
    if (r.left() < (size_t)longs * 8) { r.ok = false; return false; }

    if (out) {
        const uint8_t* base = r.p + r.o;
        uint64_t mask = (bits >= 64) ? ~0ull : ((1ull << bits) - 1);
        for (int i = 0; i < entries; i++) {
            int li = i / per;
            if (li >= longs) { (*out)[i] = 0; continue; }
            int sh = (i % per) * bits;
            const uint8_t* lp = base + (size_t)li * 8;
            uint64_t L = 0;
            for (int k = 0; k < 8; k++) L = (L << 8) | lp[k];
            uint32_t v = (uint32_t)((L >> sh) & mask);
            if (indirect) {
                (*out)[i] = (v < pal.size()) ? (uint16_t)pal[v] : 0;
            } else {
                (*out)[i] = (uint16_t)v;
            }
        }
    }
    r.skip((size_t)longs * 8);
    return r.ok;
}

void NetClient::read_bitset(Reader& r, std::vector<uint64_t>& out) {
    int n = r.varint();
    if (!r.ok || n < 0 || n > 64) { r.ok = false; out.clear(); return; }
    out.resize(n);
    for (int i = 0; i < n; i++) out[i] = r.u64();
}

bool NetClient::bitset_get(const std::vector<uint64_t>& bs, int bit) {
    int w = bit >> 6;
    if (w < 0 || (size_t)w >= bs.size()) return false;
    return ((bs[w] >> (bit & 63)) & 1ull) != 0;
}

void NetClient::read_light_data(Reader& r, Chunk& c, std::vector<int>* touched_sections) {
    std::vector<uint64_t> skyYMask, blockYMask, emptySkyYMask, emptyBlockYMask;
    read_bitset(r, skyYMask);
    read_bitset(r, blockYMask);
    read_bitset(r, emptySkyYMask);
    read_bitset(r, emptyBlockYMask);
    if (!r.ok) return;

    auto mark_touched = [&](int sy) {
        if (!touched_sections || sy < 0 || sy >= c.nsec) return;
        for (int v : *touched_sections) if (v == sy) return;
        touched_sections->push_back(sy);
    };

    c.detach_light();
    int max_bits = std::max({(int)skyYMask.size(), (int)blockYMask.size(),
                             (int)emptySkyYMask.size(), (int)emptyBlockYMask.size()}) * 64;
    max_bits = std::max(max_bits, c.nsec + 2);

    for (int bit = 0; bit < max_bits; bit++) {
        int sy = bit - 1;
        if (sy >= 0 && sy < c.nsec) {
            if (bitset_get(emptySkyYMask, bit)) {
                uint8_t* dst = c.light->data() + (size_t)sy * 4096;
                for (int k = 0; k < 4096; k++) dst[k] &= 0x0F;
                mark_touched(sy);
            }
            if (bitset_get(emptyBlockYMask, bit)) {
                uint8_t* dst = c.light->data() + (size_t)sy * 4096;
                for (int k = 0; k < 4096; k++) dst[k] &= 0xF0;
                mark_touched(sy);
            }
        }
    }

    int n_sky = r.varint();
    if (!r.ok || n_sky < 0 || n_sky > 256) return;
    int sky_read = 0;
    for (int bit = 0; bit < (int)skyYMask.size() * 64 && sky_read < n_sky && r.ok; bit++) {
        if (!bitset_get(skyYMask, bit)) continue;
        int len = r.varint();
        if (!r.ok || len < 0 || r.left() < (size_t)len) { r.ok = false; return; }
        int sy = bit - 1;
        if (sy >= 0 && sy < c.nsec && len == 2048) {
            const uint8_t* src = r.p + r.o;
            uint8_t* dst = c.light->data() + (size_t)sy * 4096;
            for (int b = 0; b < 2048; b++) {
                uint8_t byte = src[b];
                dst[b * 2]     = (uint8_t)((dst[b * 2]     & 0x0F) | ((byte & 0x0F) << 4));
                dst[b * 2 + 1] = (uint8_t)((dst[b * 2 + 1] & 0x0F) | (byte & 0xF0));
            }
            mark_touched(sy);
        }
        r.skip((size_t)len);
        sky_read++;
    }
    while (sky_read < n_sky && r.ok) {
        int len = r.varint();
        if (!r.ok || len < 0 || r.left() < (size_t)len) { r.ok = false; return; }
        r.skip((size_t)len);
        sky_read++;
    }

    int n_blk = r.varint();
    if (!r.ok || n_blk < 0 || n_blk > 256) return;
    int blk_read = 0;
    for (int bit = 0; bit < (int)blockYMask.size() * 64 && blk_read < n_blk && r.ok; bit++) {
        if (!bitset_get(blockYMask, bit)) continue;
        int len = r.varint();
        if (!r.ok || len < 0 || r.left() < (size_t)len) { r.ok = false; return; }
        int sy = bit - 1;
        if (sy >= 0 && sy < c.nsec && len == 2048) {
            const uint8_t* src = r.p + r.o;
            uint8_t* dst = c.light->data() + (size_t)sy * 4096;
            for (int b = 0; b < 2048; b++) {
                uint8_t byte = src[b];
                dst[b * 2]     = (uint8_t)((dst[b * 2]     & 0xF0) | (byte & 0x0F));
                dst[b * 2 + 1] = (uint8_t)((dst[b * 2 + 1] & 0xF0) | ((byte >> 4) & 0x0F));
            }
            mark_touched(sy);
        }
        r.skip((size_t)len);
        blk_read++;
    }
}

void NetClient::on_chunk(Reader& r) {
    const auto& prof = mc_proto::active();
    int cx = r.i32(), cz = r.i32();
    if (prof.chunk_heightmaps_is_nbt) {
        skip_nbt_root(r);
    } else {
        int nh = r.varint();
        for (int i = 0; i < nh && r.ok; i++) { r.varint(); int n = r.varint(); r.skip((size_t)n * 8); }
    }
    int size = r.varint();
    if (!r.ok || size < 0 || (size_t)size > r.left()) return;
    Reader d(r.p + r.o, size);
    r.skip((size_t)size);
    int minY = world->minY;
    int nsec = world->height / 16;
    std::vector<uint16_t> blocks;
    std::vector<uint16_t> biomes;
    std::vector<uint16_t> sec(4096);
    std::vector<uint16_t> bsec(64);
    while (d.left() > 0) {
        d.u16();   // solid block count
        if (prof.chunk_section_has_fluid_count) d.u16();
        if (!read_container(d, 4096, 4, 8, &sec)) break;
        if (!read_container(d, 64, 1, 3, &bsec)) break;
        blocks.insert(blocks.end(), sec.begin(), sec.end());
        biomes.insert(biomes.end(), bsec.begin(), bsec.end());
        if (!d.ok) break;
    }
    int got = (int)(blocks.size() / 4096);
    if (got <= 0) return;
    if (mc_proto::remap().loaded_pv != 776) {
        const auto& rm = mc_proto::remap();
        size_t total = (size_t)got * 4096;
        for (size_t i = 0; i < total; i++) {
            blocks[i] = (uint16_t)rm.block_s2c((int)blocks[i]);
        }
    }
    auto c = std::make_shared<Chunk>(cx, cz, minY, got);
    std::copy(blocks.begin(), blocks.begin() + (size_t)got * 4096, c->blocks->begin());
    if (biomes.size() >= (size_t)got * 64) {
        std::copy(biomes.begin(), biomes.begin() + (size_t)got * 64, c->biomes->begin());
    }
    int nbe = r.varint();
    struct PendingSign { int x, y, z; SignData sd; };
    std::vector<PendingSign> parsed_signs;
    for (int i = 0; i < nbe && r.ok; i++) {
        uint8_t packedXZ = r.u8();
        int16_t wy = (int16_t)r.u16();
        int be_type = r.varint();
        int tt = r.u8();
        if ((be_type == 7 || be_type == 8) && tt == 10) {
            SignData sd;
            parse_sign_nbt(r, sd);
            int lx = (packedXZ >> 4) & 15;
            int lz = packedXZ & 15;
            parsed_signs.push_back({cx * 16 + lx, (int)wy, cz * 16 + lz, sd});
        } else if (tt != 0) {
            if (prof.nbt_root_is_named && tt == 10) {
                uint16_t nl = r.u16();
                r.skip(nl);
            }
            nbt_skip(r, tt);
        }
    }
    if (r.ok && r.left() > 0) {
        read_light_data(r, *c);
    }
    world->add_chunk(c);
    for (const auto& ps : parsed_signs) {
        world->set_sign(ps.x, ps.y, ps.z, ps.sd);
    }
    chunksLoaded++;
    log_debug("[RECV_CHUNK] (" + std::to_string(cx) + ", " + std::to_string(cz) + ") got=" + std::to_string(got));
    (void)nsec;
}

// ------------------------------------------------------------------ NBT & item stack codecs
void NetClient::skip_nbt_root(Reader& r) {
    int t = r.u8();
    if (!r.ok || t == 0) return;
    if (mc_proto::active().nbt_root_is_named && t == 10) {
        uint16_t nl = r.u16();
        r.skip(nl);
    }
    if (r.ok) nbt_skip(r, t);
}

void NetClient::skip_mob_effect_details(Reader& r) {
    r.varint(); // amplifier
    r.varint(); // duration
    r.u8();     // ambient
    r.u8();     // showParticles
    r.u8();     // showIcon
    if (r.u8() && r.ok) skip_mob_effect_details(r); // hiddenEffect
}

void NetClient::skip_firework_explosion(Reader& r) {
    r.varint(); // shape
    int n1 = r.varint();
    for (int j = 0; j < n1 && r.ok; j++) r.i32();
    int n2 = r.varint();
    for (int j = 0; j < n2 && r.ok; j++) r.i32();
    r.u8(); // hasTrail
    r.u8(); // hasTwinkle
}

void NetClient::write_nbt_slot(Writer& w, const SlotItem& item) {
    if (item.id > 0 && item.count > 0) {
        w.u8(1);
        w.varint(mc_proto::remap().item_c2s(item.id));
        w.u8((uint8_t)std::clamp(item.count, 1, 127));
        w.u8(0); // TAG_End (no NBT)
    } else {
        w.u8(0);
    }
}

void NetClient::write_component_slot(Writer& w, const SlotItem& item) {
    if (item.id > 0 && item.count > 0) {
        w.varint(item.count);
        w.varint(mc_proto::remap().item_c2s(item.id));
        w.varint(0); // added data components
        w.varint(0); // removed data components
    } else {
        w.varint(0); // empty stack
    }
}

SlotItem NetClient::read_item_stack(Reader& r) {
    SlotItem item;
    const int sf = mc_proto::active().slot_format;
    if (sf <= 1) {
        // slot_format 0: 1.20.1 NamedNBT, 1: 1.20.4 NamelessNBT
        uint8_t present = r.u8();
        if (!r.ok || present == 0) return item;
        item.id = mc_proto::remap().item_s2c(r.varint());
        item.count = (int)r.u8();
        skip_nbt_root(r);
        if (!r.ok || item.count <= 0) {
            item.id = 0;
            item.count = 0;
        }
        return item;
    }

    item.count = r.varint();
    if (item.count <= 0 || !r.ok) {
        item.count = 0;
        item.id = 0;
        return item;
    }
    item.id = mc_proto::remap().item_s2c(r.varint());
    int num_added = r.varint();
    int num_removed = r.varint();
    for (int i = 0; i < num_added && r.ok; i++) {
        int comp_type = mc_proto::remap().comp_s2c(r.varint());
        if (!r.ok || comp_type < 0) { r.ok = false; break; }
        if (comp_type == mc_proto::data_comp::EMPTY_UNIT) continue; // 0-byte legacy unit component
        switch (comp_type) {
        case mc_proto::data_comp::CUSTOM_DATA:
        case mc_proto::data_comp::CUSTOM_NAME:
        case mc_proto::data_comp::ITEM_NAME:
        case mc_proto::data_comp::MAP_DECORATIONS:
        case mc_proto::data_comp::BUCKET_ENTITY_DATA:
        case mc_proto::data_comp::RECIPES:
        case mc_proto::data_comp::CONTAINER_LOOT:
            skip_nbt_root(r);
            break;
        case mc_proto::data_comp::LOCK:
            if (sf <= 3) r.str();
            else skip_nbt_root(r);
            break;
        case mc_proto::data_comp::MAX_DAMAGE:
            item.max_damage = r.varint();
            break;
        case mc_proto::data_comp::DAMAGE:
            item.damage = r.varint();
            break;
        case mc_proto::data_comp::MAX_STACK_SIZE:
        case mc_proto::data_comp::RARITY:
        case mc_proto::data_comp::REPAIR_COST:
        case mc_proto::data_comp::ENCHANTABLE:
        case mc_proto::data_comp::ADDITIONAL_TRADE_COST:
        case mc_proto::data_comp::DYE:
        case mc_proto::data_comp::MAP_ID:
        case mc_proto::data_comp::MAP_POST_PROCESSING:
        case mc_proto::data_comp::OMINOUS_BOTTLE_AMPLIFIER:
        case mc_proto::data_comp::BASE_COLOR:
            r.varint();
            break;
        case mc_proto::data_comp::UNBREAKABLE:
            if (sf <= 5) r.u8(); // showInTooltip
            break;
        case mc_proto::data_comp::CREATIVE_SLOT_LOCK:
        case mc_proto::data_comp::INTANGIBLE_PROJECTILE:
        case mc_proto::data_comp::GLIDER:
            break;
        case mc_proto::data_comp::USE_EFFECTS:
            r.u8(); r.u8(); r.f32();
            break;
        case mc_proto::data_comp::MINIMUM_ATTACK_CHARGE:
        case mc_proto::data_comp::POTION_DURATION_SCALE:
            r.f32();
            break;
        case mc_proto::data_comp::DAMAGE_TYPE: {
            if (r.u8()) {
                int h = r.varint();
                if (h == 0) { r.str(); r.varint(); r.f32(); r.varint(); }
            } else {
                r.str();
            }
            break;
        }
        case mc_proto::data_comp::ITEM_MODEL:
        case mc_proto::data_comp::DAMAGE_RESISTANT:
        case mc_proto::data_comp::TOOLTIP_STYLE:
        case mc_proto::data_comp::NOTE_BLOCK_SOUND:
            r.str();
            break;
        case mc_proto::data_comp::LORE: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) skip_nbt_root(r);
            break;
        }
        case mc_proto::data_comp::ENCHANTMENTS:
        case mc_proto::data_comp::STORED_ENCHANTMENTS: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) { r.varint(); r.varint(); }
            if (sf <= 5) r.u8(); // showInTooltip
            break;
        }
        case mc_proto::data_comp::ATTRIBUTE_MODIFIERS: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) {
                r.varint(); // Holder<Attribute>
                if (sf == 2) {
                    r.skip(16); // UUID (1.20.6)
                    r.str();    // modifier name
                } else {
                    r.str();    // modifier id (ResourceLocation)
                }
                r.f64();    // amount
                r.varint(); // operation
                r.varint(); // EquipmentSlotGroup
                if (sf >= 7) {
                    int dt = r.varint(); // Display type (1.21.6+)
                    if (dt == 2) skip_nbt_root(r); // override text Component
                }
            }
            if (sf <= 5) r.u8(); // showInTooltip
            break;
        }
        case mc_proto::data_comp::CUSTOM_MODEL_DATA: {
            if (sf <= 4) {
                r.varint();
            } else {
                int nf = r.varint(); for (int j = 0; j < nf && r.ok; j++) r.f32();
                int nb = r.varint(); for (int j = 0; j < nb && r.ok; j++) r.u8();
                int ns = r.varint(); for (int j = 0; j < ns && r.ok; j++) r.str();
                int nc = r.varint(); for (int j = 0; j < nc && r.ok; j++) r.i32();
            }
            break;
        }
        case mc_proto::data_comp::TOOLTIP_DISPLAY: {
            r.u8();
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) r.varint();
            break;
        }
        case mc_proto::data_comp::ENCHANTMENT_GLINT_OVERRIDE:
            r.u8();
            break;
        case mc_proto::data_comp::FOOD: {
            r.varint(); r.f32(); r.u8(); // nutrition, saturation, canAlwaysEat
            if (sf <= 3) {
                r.f32(); // eatSeconds (1.20.6 & 1.21.1)
                if (sf == 3) {
                    if (r.u8()) (void)read_item_stack(r); // usingConvertsTo (1.21.1)
                }
                int neff = r.varint();
                for (int j = 0; j < neff && r.ok; j++) {
                    r.varint(); // effect id
                    skip_mob_effect_details(r);
                    r.f32();    // probability
                }
            }
            break;
        }
        case mc_proto::data_comp::USE_REMAINDER:
            (void)read_item_stack(r);
            break;
        case mc_proto::data_comp::USE_COOLDOWN:
            r.f32();
            if (r.u8()) r.str();
            break;
        case mc_proto::data_comp::WEAPON:
            r.varint(); r.f32();
            break;
        case mc_proto::data_comp::DYED_COLOR:
            r.i32();
            if (sf <= 5) r.u8(); // showInTooltip
            break;
        case mc_proto::data_comp::MAP_COLOR:
            r.i32();
            break;
        case mc_proto::data_comp::CHARGED_PROJECTILES:
        case mc_proto::data_comp::BUNDLE_CONTENTS:
        case mc_proto::data_comp::CONTAINER: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) (void)read_item_stack(r);
            break;
        }
        case mc_proto::data_comp::POTION_CONTENTS: {
            if (r.u8()) r.varint();
            if (r.u8()) r.i32();
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) {
                r.varint();
                skip_mob_effect_details(r);
            }
            if (sf >= 4) {
                if (r.u8()) r.str(); // customName (1.21.2+)
            }
            break;
        }
        case mc_proto::data_comp::WRITABLE_BOOK_CONTENT: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) {
                r.str();
                if (r.u8()) r.str();
            }
            break;
        }
        case mc_proto::data_comp::WRITTEN_BOOK_CONTENT: {
            r.str();
            if (r.u8()) r.str();
            r.str();
            r.varint();
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) {
                skip_nbt_root(r);
                if (r.u8()) skip_nbt_root(r);
            }
            r.u8();
            break;
        }
        case mc_proto::data_comp::ENTITY_DATA:
        case mc_proto::data_comp::BLOCK_ENTITY_DATA:
            if (sf >= 8) r.varint(); // leading type id (1.21.10+)
            skip_nbt_root(r);
            break;
        case mc_proto::data_comp::FIREWORK_EXPLOSION:
            skip_firework_explosion(r);
            break;
        case mc_proto::data_comp::FIREWORKS: {
            r.varint();
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) skip_firework_explosion(r);
            break;
        }
        case mc_proto::data_comp::POT_DECORATIONS: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) r.varint();
            break;
        }
        case mc_proto::data_comp::BLOCK_STATE: {
            int cnt = r.varint();
            for (int j = 0; j < cnt && r.ok; j++) { r.str(); r.str(); }
            break;
        }
        default:
            if (comp_type >= mc_proto::data_comp::VARINT_TRAILING_MIN &&
                comp_type <= mc_proto::data_comp::VARINT_TRAILING_MAX &&
                comp_type != mc_proto::data_comp::VARINT_TRAILING_SKIP) {
                r.varint();
            } else {
                log_debug("[ITEM_COMP_UNKNOWN] type=" + std::to_string(comp_type));
                r.ok = false;
            }
            break;
        }
    }
    for (int i = 0; i < num_removed && r.ok; i++) {
        r.varint(); // removed component type id
    }
    return item;
}
