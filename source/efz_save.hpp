#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <sys/stat.h>

namespace efz {

struct SavedConfig {
    int32_t fps_idx = 1;       // 0=30FPS, 1=60FPS
    int32_t dmg_idx = 1;       // 0=50%, 1=100%, 2=200%
    int32_t fx_idx  = 1;       // 0=Simple, 1=Normal
    int32_t cpu_lv  = 2;       // 1..4
    int32_t rounds_to_win = 2; // 1..3
    int32_t bgm_vol = 80;      // 0..100
    int32_t se_vol  = 90;      // 0..100
};

struct CharRecord {
    int32_t uses = 0;
    int32_t wins = 0;
    int32_t losses = 0;
    int32_t max_damage = 0;
    int32_t max_combo = 0;
};

struct ReplaySlot {
    bool valid = false;
    int32_t p1_slot = 0;
    int32_t p2_slot = 1;
    int32_t stage_idx = 0;
    std::vector<uint16_t> p1_frames;
    std::vector<uint16_t> p2_frames;
};

namespace detail {

constexpr uint32_t kSaveVersion = 1u;
constexpr uint32_t kMagicCfg    = 0x47464345u; // "ECFG"
constexpr uint32_t kMagicRec    = 0x43455245u; // "EREC"
constexpr uint32_t kMagicRep    = 0x50455245u; // "EREP"
constexpr uint32_t kMaxRepFrames = 18000u;

struct SaveHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t payload_size;
    uint32_t crc32;
};

inline uint32_t calc_crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

inline void ensure_save_dir(const std::string& data_root) {
    if (data_root.empty()) return;
    mkdir(data_root.c_str(), 0755);
    std::string dir = data_root + "/save";
    mkdir(dir.c_str(), 0755);
}

inline bool write_checked_file(const std::string& path, uint32_t magic,
                               const void* payload, size_t payload_size) {
    SaveHeader hdr;
    hdr.magic = magic;
    hdr.version = kSaveVersion;
    hdr.payload_size = static_cast<uint32_t>(payload_size);
    hdr.crc32 = calc_crc32(static_cast<const uint8_t*>(payload), payload_size);

    std::string tmp_path = path + ".tmp";
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return false;
        ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        if (payload_size > 0) {
            ofs.write(reinterpret_cast<const char*>(payload), static_cast<std::streamsize>(payload_size));
        }
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::remove(tmp_path.c_str());
            return false;
        }
    }
    // Switch FAT32/exFAT requires removing destination before rename
    std::remove(path.c_str());
    if (std::rename(tmp_path.c_str(), path.c_str()) != 0) {
        std::remove(tmp_path.c_str());
        return false;
    }
    return true;
}

inline bool read_checked_file(const std::string& path, uint32_t expected_magic,
                              std::vector<uint8_t>& out_payload, size_t max_payload_bytes) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;

    SaveHeader hdr{};
    ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!ifs.good()) return false;
    if (hdr.magic != expected_magic || hdr.version != kSaveVersion) return false;
    if (hdr.payload_size > max_payload_bytes) return false;

    out_payload.resize(hdr.payload_size);
    if (hdr.payload_size > 0) {
        ifs.read(reinterpret_cast<char*>(out_payload.data()),
                 static_cast<std::streamsize>(hdr.payload_size));
        if (!ifs.good()) return false;
    }
    uint32_t actual_crc = calc_crc32(out_payload.data(), out_payload.size());
    return actual_crc == hdr.crc32;
}

} // namespace detail

inline bool save_config(const std::string& data_root, const SavedConfig& cfg) {
    detail::ensure_save_dir(data_root);
    return detail::write_checked_file(data_root + "/save/config.bin",
                                      detail::kMagicCfg, &cfg, sizeof(cfg));
}

inline bool load_config(const std::string& data_root, SavedConfig& out_cfg) {
    std::vector<uint8_t> buf;
    if (!detail::read_checked_file(data_root + "/save/config.bin",
                                   detail::kMagicCfg, buf, sizeof(SavedConfig))) {
        return false;
    }
    if (buf.size() != sizeof(SavedConfig)) return false;
    SavedConfig tmp{};
    std::memcpy(&tmp, buf.data(), sizeof(SavedConfig));
    out_cfg.fps_idx       = std::max<int32_t>(0, std::min<int32_t>(1, tmp.fps_idx));
    out_cfg.dmg_idx       = std::max<int32_t>(0, std::min<int32_t>(2, tmp.dmg_idx));
    out_cfg.fx_idx        = std::max<int32_t>(0, std::min<int32_t>(1, tmp.fx_idx));
    out_cfg.cpu_lv        = std::max<int32_t>(1, std::min<int32_t>(4, tmp.cpu_lv));
    out_cfg.rounds_to_win = std::max<int32_t>(1, std::min<int32_t>(3, tmp.rounds_to_win));
    out_cfg.bgm_vol       = std::max<int32_t>(0, std::min<int32_t>(100, tmp.bgm_vol));
    out_cfg.se_vol        = std::max<int32_t>(0, std::min<int32_t>(100, tmp.se_vol));
    return true;
}

inline bool save_records(const std::string& data_root, const CharRecord records[24]) {
    detail::ensure_save_dir(data_root);
    return detail::write_checked_file(data_root + "/save/records.bin",
                                      detail::kMagicRec, records, sizeof(CharRecord) * 24);
}

inline bool load_records(const std::string& data_root, CharRecord records[24]) {
    std::vector<uint8_t> buf;
    if (!detail::read_checked_file(data_root + "/save/records.bin",
                                   detail::kMagicRec, buf, sizeof(CharRecord) * 24)) {
        return false;
    }
    if (buf.size() != sizeof(CharRecord) * 24) return false;
    std::memcpy(records, buf.data(), sizeof(CharRecord) * 24);
    for (int i = 0; i < 24; ++i) {
        records[i].uses       = std::max<int32_t>(0, records[i].uses);
        records[i].wins       = std::max<int32_t>(0, records[i].wins);
        records[i].losses     = std::max<int32_t>(0, records[i].losses);
        records[i].max_damage = std::max<int32_t>(0, records[i].max_damage);
        records[i].max_combo  = std::max<int32_t>(0, records[i].max_combo);
    }
    return true;
}

inline bool save_replay_slot(const std::string& data_root, int slot_idx, const ReplaySlot& rs) {
    if (slot_idx < 0 || slot_idx >= 9 || !rs.valid) return false;
    detail::ensure_save_dir(data_root);
    uint32_t n = static_cast<uint32_t>(
        std::min<size_t>(detail::kMaxRepFrames, std::min(rs.p1_frames.size(), rs.p2_frames.size())));
    std::vector<uint8_t> buf(16 + static_cast<size_t>(n) * 4);
    int32_t meta[4] = {rs.p1_slot, rs.p2_slot, rs.stage_idx, static_cast<int32_t>(n)};
    std::memcpy(buf.data(), meta, 16);
    if (n > 0) {
        std::memcpy(buf.data() + 16, rs.p1_frames.data(), static_cast<size_t>(n) * 2);
        std::memcpy(buf.data() + 16 + static_cast<size_t>(n) * 2, rs.p2_frames.data(), static_cast<size_t>(n) * 2);
    }
    char path[256];
    std::snprintf(path, sizeof(path), "%s/save/replay_%d.bin", data_root.c_str(), slot_idx);
    return detail::write_checked_file(path, detail::kMagicRep, buf.data(), buf.size());
}

inline bool load_replay_slot(const std::string& data_root, int slot_idx, ReplaySlot& out_rs) {
    out_rs = ReplaySlot{};
    if (slot_idx < 0 || slot_idx >= 9) return false;
    char path[256];
    std::snprintf(path, sizeof(path), "%s/save/replay_%d.bin", data_root.c_str(), slot_idx);
    std::vector<uint8_t> buf;
    constexpr size_t kMaxBytes = 16 + static_cast<size_t>(detail::kMaxRepFrames) * 4;
    if (!detail::read_checked_file(path, detail::kMagicRep, buf, kMaxBytes)) return false;
    if (buf.size() < 16) return false;
    int32_t meta[4] = {};
    std::memcpy(meta, buf.data(), 16);
    uint32_t n = static_cast<uint32_t>(meta[3]);
    if (n > detail::kMaxRepFrames || buf.size() != 16 + static_cast<size_t>(n) * 4) return false;
    out_rs.valid = true;
    out_rs.p1_slot = std::max<int32_t>(0, std::min<int32_t>(23, meta[0]));
    out_rs.p2_slot = std::max<int32_t>(0, std::min<int32_t>(23, meta[1]));
    out_rs.stage_idx = std::max<int32_t>(0, std::min<int32_t>(22, meta[2]));
    out_rs.p1_frames.resize(n);
    out_rs.p2_frames.resize(n);
    if (n > 0) {
        std::memcpy(out_rs.p1_frames.data(), buf.data() + 16, static_cast<size_t>(n) * 2);
        std::memcpy(out_rs.p2_frames.data(), buf.data() + 16 + static_cast<size_t>(n) * 2, static_cast<size_t>(n) * 2);
    }
    return true;
}

inline int load_all_replays(const std::string& data_root, ReplaySlot slots[9]) {
    int loaded = 0;
    for (int i = 0; i < 9; ++i) {
        if (load_replay_slot(data_root, i, slots[i])) loaded++;
    }
    return loaded;
}

} // namespace efz
