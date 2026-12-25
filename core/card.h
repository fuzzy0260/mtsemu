/* A small FAT16 card image from files in memory, as tools/mkcard.py makes it. */
#pragma once
#include <map>
#include <string>
#include <vector>
struct Node { bool dir = false; std::string data; std::map<std::string, Node> sub; };
class Card {
    enum { SPC = 4, RES = 1, NROOT = 512, TOT = 65536, START = 128, FSZ = (TOT / SPC * 2 + 511) / 512, DATA0 = RES + 2 * FSZ + NROOT * 32 / 512 };
    std::string img = std::string(TOT * 512, '\0'); std::vector<unsigned> fat{ 0xfff8, 0xffff };
    static void le(std::string &s, unsigned v, int n) { while (n--) { s += (char)v; v >>= 8; } }
    void put(size_t at, const std::string &b) { if (at + b.size() <= img.size()) img.replace(at, b.size(), b); }
    size_t at(unsigned c) { return (size_t)(DATA0 + (c - 2) * SPC) * 512; }
    unsigned store(const std::string &b) {
        if (b.empty()) return 0;
        unsigned n = (unsigned)((b.size() + SPC * 512 - 1) / (SPC * 512)), c = (unsigned)fat.size();
        for (unsigned i = 1; i < n; i++) fat.push_back(c + i);
        fat.push_back(0xffff); put(at(c), b); return c;
    }
    static std::string ent(const std::string &nm, int attr, unsigned c, unsigned sz) { std::string s = nm; s += (char)attr; s.append(10, '\0'); le(s, 0, 2); le(s, (28 << 9) | 0x21, 2); le(s, c, 2); le(s, sz, 4); return s; }
    std::string entries(const std::map<std::string, Node> &m, unsigned me) {
        std::string out; int k = 0;
        for (auto &e : m) {
            char sn[16]; snprintf(sn, sizeof sn, "F%07d   ", k++); unsigned ck = 0; for (int i = 0; i < 11; i++) ck = (((ck >> 1) | ((ck & 1) << 7)) + (unsigned char)sn[i]) & 255;
            std::vector<unsigned> u(e.first.begin(), e.first.end()); if (u.size() % 13) u.push_back(0); while (u.size() % 13) u.push_back(0xffff);
            for (int i = (int)u.size() / 13 - 1, last = i; i >= 0; i--) {
                std::string q; for (int j = 0; j < 13; j++) le(q, u[i * 13 + j], 2);
                out += (char)((i + 1) | (i == last ? 0x40 : 0)); out += q.substr(0, 10); out += (char)15; out += '\0'; out += (char)ck; out += q.substr(10, 12); out.append(2, '\0'); out += q.substr(22);
            }
            unsigned c = e.second.dir ? folder(e.second.sub, me) : store(e.second.data);
            out += ent(sn, e.second.dir ? 0x10 : 0x20, c, e.second.dir ? 0 : (unsigned)e.second.data.size());
        }
        return out;
    }
    unsigned folder(const std::map<std::string, Node> &m, unsigned parent) {
        size_t n = 3; for (auto &e : m) n += (e.first.size() + 12) / 13 + 2;
        unsigned me = store(std::string(n * 32, '\1')); std::string b = ent(".          ", 0x10, me, 0) + ent("..         ", 0x10, parent, 0) + entries(m, me);
        b.resize(n * 32, '\0'); put(at(me), b); return me;
    }
public:
    std::string build(const Node &root) {
        put((RES + 2 * FSZ) * 512, entries(root.sub, 0)); std::string f; for (unsigned v : fat) le(f, v, 2);
        put(RES * 512, f); put((RES + FSZ) * 512, f);
        std::string b("\xeb\x3c\x90MSDOS5.0", 11); le(b, 512, 2); le(b, SPC, 1); le(b, RES, 2); le(b, 2, 1); le(b, NROOT, 2); le(b, 0, 2); le(b, 0xf8, 1); le(b, FSZ, 2); le(b, 63, 2); le(b, 16, 2); le(b, START, 4); le(b, TOT, 4);
        b += std::string("\x80\0\x29\1\2\3\4MTSEMU     FAT16   ", 26); put(0, b); put(510, "\x55\xaa");
        std::string m(START * 512, '\0'), p("\0\1\1\0\x0b\xfe\xff\xff", 8); le(p, START, 4); le(p, TOT, 4); m.replace(446, 16, p); m.replace(510, 2, "\x55\xaa"); return m + img;
    }
};
