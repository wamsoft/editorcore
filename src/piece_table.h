// Piece table taken from miu (https://github.com/kenjinote/miu),
// include/MiuCore.h lines 431-698 at commit e94b1e3d9256cf0d851e5795db8830df0531ba6b.
// Copyright (c) 2025 kenjinote (hack.jp). MIT License: see third_party/miu/LICENSE.txt.
// Changes: moved into namespace ec::detail; no functional changes.
#pragma once
#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace ec::detail {

struct Piece {
    bool isOriginal;
    size_t start;
    size_t len;
};

struct PieceTable {
    const char* origPtr = nullptr;
    size_t origSize = 0;
    mutable size_t totalLength = 0;
    std::string addBuf;
    std::vector<Piece> pieces;
    mutable size_t cachedIdx = 0;
    mutable size_t cachedStart = 0;

    void syncTotalLengthIfNeeded() const noexcept {
        if (totalLength == 0 && !pieces.empty()) {
            size_t s = 0;
            for (const auto& p : pieces) s += p.len;
            totalLength = s;
        }
    }

    void initFromFile(const char* data, size_t size) {
        origPtr = data;
        origSize = size;
        totalLength = size;
        pieces.clear();
        addBuf.clear();
        cachedIdx = 0;
        cachedStart = 0;
        if (size > 0) pieces.push_back({ true, 0, size });
    }

    void initEmpty() {
        origPtr = nullptr;
        origSize = 0;
        totalLength = 0;
        pieces.clear();
        addBuf.clear();
        cachedIdx = 0;
        cachedStart = 0;
    }

    size_t length() const noexcept {
        syncTotalLengthIfNeeded();
        return totalLength;
    }

    // Locate the piece containing byte offset `pos` (where 0 <= pos < totalLength) in O(1) for sequential/nearby access
    bool locatePiece(size_t pos, size_t& outIdx, size_t& outStart) const noexcept {
        syncTotalLengthIfNeeded();
        if (pieces.empty() || pos >= totalLength) return false;
        if (pieces.size() == 1) {
            outIdx = 0;
            outStart = 0;
            cachedIdx = 0;
            cachedStart = 0;
            return true;
        }
        if (cachedIdx < pieces.size()) {
            const Piece& cp = pieces[cachedIdx];
            if (pos >= cachedStart && pos < cachedStart + cp.len) {
                outIdx = cachedIdx;
                outStart = cachedStart;
                return true;
            }
            if (pos >= cachedStart + cp.len) {
                // Walk forward from cachedIdx
                size_t cur = cachedStart + cp.len;
                for (size_t i = cachedIdx + 1; i < pieces.size(); ++i) {
                    const Piece& p = pieces[i];
                    if (pos < cur + p.len) {
                        cachedIdx = i;
                        cachedStart = cur;
                        outIdx = i;
                        outStart = cur;
                        return true;
                    }
                    cur += p.len;
                }
            } else if (cachedIdx > 0) {
                // Decide whether walking backward from cachedIdx or forward from 0 is shorter
                if (cachedStart - pos <= pos) {
                    size_t cur = cachedStart;
                    for (size_t i = cachedIdx; i > 0; --i) {
                        const Piece& p = pieces[i - 1];
                        cur -= p.len;
                        if (pos >= cur && pos < cur + p.len) {
                            cachedIdx = i - 1;
                            cachedStart = cur;
                            outIdx = i - 1;
                            outStart = cur;
                            return true;
                        }
                    }
                }
            }
        }
        size_t cur = 0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            const Piece& p = pieces[i];
            if (cur + p.len <= pos) { cur += p.len; continue; }
            cachedIdx = i;
            cachedStart = cur;
            outIdx = i;
            outStart = cur;
            return true;
        }
        return false;
    }

    std::string getRange(size_t pos, size_t count) const {
        std::string out;
        getRange(pos, count, out);
        return out;
    }

    std::string getText(size_t pos, size_t count) const {
        return getRange(pos, count);
    }

    void getRange(size_t pos, size_t count, std::string& out) const {
        syncTotalLengthIfNeeded();
        out.clear();
        if (count == 0 || pos >= totalLength) return;
        if (count > totalLength - pos) count = totalLength - pos;
        out.reserve(count);

        size_t idx = 0, cur = 0;
        if (!locatePiece(pos, idx, cur)) return;

        for (; idx < pieces.size(); ++idx) {
            const Piece& p = pieces[idx];
            size_t localStart = (pos > cur) ? (pos - cur) : 0;
            size_t take = std::min(p.len - localStart, count - out.size());
            if (take == 0) break;
            if (p.isOriginal) out.append(origPtr + p.start + localStart, take);
            else out.append(addBuf.data() + p.start + localStart, take);
            if (out.size() >= count) {
                cachedIdx = idx;
                cachedStart = cur;
                break;
            }
            cur += p.len;
        }
    }

    void insert(size_t pos, const std::string& s) {
        if (s.empty()) return;
        syncTotalLengthIfNeeded();
        if (pos > totalLength) pos = totalLength;
        size_t cur = 0;
        size_t idx = 0;
        if (!pieces.empty() && pos > 0) {
            if (pos == totalLength) {
                idx = pieces.size();
                cur = totalLength;
            } else if (locatePiece(pos, idx, cur)) {
                if (pos == cur) {
                    // Insert right before pieces[idx]
                }
            }
        }
        if (idx < pieces.size()) {
            Piece p = pieces[idx];
            size_t offsetInPiece = pos - cur;
            if (offsetInPiece > 0 && offsetInPiece < p.len) {
                pieces[idx] = { p.isOriginal, p.start, offsetInPiece };
                pieces.insert(pieces.begin() + idx + 1, { p.isOriginal, p.start + offsetInPiece, p.len - offsetInPiece });
                cur += offsetInPiece;
                idx++;
            } else if (offsetInPiece == p.len) {
                cur += p.len;
                idx++;
            }
        } else {
            idx = pieces.size();
            cur = totalLength;
        }
        size_t addStart = addBuf.size();
        addBuf.append(s);
        pieces.insert(pieces.begin() + idx, { false, addStart, s.size() });
        totalLength += s.size();
        coalesceAround(idx, cur);
    }

    void erase(size_t pos, size_t count) {
        syncTotalLengthIfNeeded();
        if (count == 0 || pos >= totalLength) return;
        if (count > totalLength - pos) count = totalLength - pos;
        size_t idx = 0, cur = 0;
        if (!locatePiece(pos, idx, cur)) return;
        size_t remaining = count;
        if (pos > cur) {
            Piece p = pieces[idx];
            size_t leftLen = pos - cur;
            pieces[idx] = { p.isOriginal, p.start, leftLen };
            pieces.insert(pieces.begin() + idx + 1, { p.isOriginal, p.start + leftLen, p.len - leftLen });
            cur += leftLen;
            idx++;
        }
        size_t erased = 0;
        while (idx < pieces.size() && remaining > 0) {
            if (pieces[idx].len <= remaining) {
                remaining -= pieces[idx].len;
                erased += pieces[idx].len;
                pieces.erase(pieces.begin() + idx);
            } else {
                pieces[idx].start += remaining;
                pieces[idx].len -= remaining;
                erased += remaining;
                remaining = 0;
            }
        }
        totalLength = (totalLength >= erased) ? (totalLength - erased) : 0;
        if (idx > 0 && idx >= pieces.size()) {
            idx = pieces.size() - 1;
            cur = (cur >= pieces[idx].len) ? (cur - pieces[idx].len) : 0;
        }
        coalesceAround(idx, cur);
    }

    void coalesceAround(size_t idx, size_t curAtIdx = 0) {
        if (pieces.empty()) {
            cachedIdx = 0;
            cachedStart = 0;
            return;
        }
        if (idx >= pieces.size()) {
            idx = pieces.size() - 1;
        }
        if (idx > 0) {
            Piece& a = pieces[idx - 1];
            Piece& b = pieces[idx];
            if (!a.isOriginal && !b.isOriginal && (a.start + a.len == b.start)) {
                if (curAtIdx >= a.len) curAtIdx -= a.len;
                a.len += b.len;
                pieces.erase(pieces.begin() + idx);
                idx--;
            }
        }
        if (idx + 1 < pieces.size()) {
            Piece& a = pieces[idx];
            Piece& b = pieces[idx + 1];
            if (!a.isOriginal && !b.isOriginal && (a.start + a.len == b.start)) {
                a.len += b.len;
                pieces.erase(pieces.begin() + idx + 1);
            }
        }
        // Re-verify cachedIdx / cachedStart so subsequent operations stay O(1)
        if (curAtIdx > 0 && idx < pieces.size()) {
            cachedIdx = idx;
            cachedStart = curAtIdx;
        } else {
            cachedIdx = 0;
            cachedStart = 0;
        }
    }

    char charAt(size_t pos) const noexcept {
        size_t idx = 0, cur = 0;
        if (!locatePiece(pos, idx, cur)) return ' ';
        const Piece& p = pieces[idx];
        size_t local = pos - cur;
        return p.isOriginal ? origPtr[p.start + local] : addBuf[p.start + local];
    }
};

}  // namespace ec::detail
