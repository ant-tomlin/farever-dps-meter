// Decides which old session logs to delete. Pure code, unit tested.
#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct LogFile { std::wstring name; uint64_t size; };

// Only names this meter writes itself: 20261219-141538.log or .csv
inline bool isSessionLog(const std::wstring& n) {
    if (n.size() != 19 || n[8] != L'-' || (n.substr(15) != L".log" && n.substr(15) != L".csv")) return false;
    for (int i = 0; i < 15; i++) if (i != 8 && (n[i] < L'0' || n[i] > L'9')) return false;
    return true;
}
// Keeps the newest sessions, up to `keep` of them and `maxBytes` in total. A session's files stay or go together.
inline std::vector<std::wstring> logsToDelete(const std::vector<LogFile>& files, size_t keep, uint64_t maxBytes) {
    std::map<std::wstring, std::vector<const LogFile*>> sessions;                // sorted by date, oldest first
    for (auto& f : files) if (isSessionLog(f.name)) sessions[f.name.substr(0, 15)].push_back(&f);
    std::vector<std::wstring> out; size_t n = 0; uint64_t bytes = 0; bool full = false;
    for (auto s = sessions.rbegin(); s != sessions.rend(); ++s) {
        uint64_t size = 0; for (auto f : s->second) size += f->size;
        if (++n > keep || bytes + size > maxBytes) full = true;
        if (full) for (auto f : s->second) out.push_back(f->name); else bytes += size;
    }
    return out;
}
