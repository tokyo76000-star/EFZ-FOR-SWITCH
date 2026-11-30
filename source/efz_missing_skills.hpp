#pragma once
#include <cstdint>
#include <string>

namespace efz {

struct FallbackSkillRule {
    int32_t move_pat_id;
    int32_t trigger_frame;
    int32_t sub_pat_id;
    int32_t dx;
    int32_t dy;
};

struct CharFallbackSkillTable {
    const char* name;
    const FallbackSkillRule* rules;
    int count;
};

static constexpr FallbackSkillRule kFallbackSkills_akane[] = {
    {268, 3, 403, 28, 38},
    {269, 1, 405, 28, 38},
    {300, 7, 406, 28, 38},
    {301, 7, 410, 28, 38},
    {302, 7, 411, 28, 38},
    {306, 6, 413, 28, 38},
    {307, 6, 414, 28, 38},
    {308, 4, 427, 28, 38},
    {310, 1, 428, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_akiko[] = {
    {304, 1, 430, 28, 38},
    {306, 1, 402, 28, 38},
    {308, 1, 403, 28, 38},
    {309, 3, 404, 28, 38},
    {310, 3, 406, 28, 38},
    {311, 3, 407, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_ayu[] = {
    {255, 1, 410, 28, 38},
    {259, 3, 411, 28, 38},
    {264, 2, 412, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_exnanase[] = {
    {251, 3, 412, 28, 38},
    {258, 2, 402, 28, 38},
    {301, 3, 409, 28, 38},
    {308, 6, 412, 28, 38},
    {320, 2, 416, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_ikumi[] = {
    {259, 1, 401, 28, 38},
    {274, 1, 401, 28, 38},
    {278, 1, 401, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_kanna[] = {
    {259, 1, 443, 28, 38},
    {263, 3, 403, 28, 38},
    {264, 3, 406, 28, 38},
    {265, 3, 407, 28, 38},
    {266, 4, 408, 28, 38},
    {267, 4, 417, 28, 38},
    {310, 2, 434, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_kano[] = {
    {253, 5, 409, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_mai[] = {
    {253, 1, 419, 28, 38},
    {260, 2, 413, 28, 38},
    {269, 2, 433, 28, 38},
    {299, 3, 408, 28, 38},
    {306, 5, 420, 28, 38},
    {307, 5, 421, 28, 38},
    {308, 5, 426, 28, 38},
    {312, 5, 410, 28, 38},
    {315, 4, 411, 28, 38},
    {316, 4, 436, 28, 38},
    {317, 4, 437, 28, 38},
    {319, 2, 439, 28, 38},
    {321, 2, 443, 28, 38},
    {323, 2, 447, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_makoto[] = {
    {310, 3, 423, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_mayu[] = {
    {253, 3, 400, 28, 38},
    {254, 3, 400, 28, 38},
    {257, 1, 400, 28, 38},
    {258, 1, 400, 28, 38},
    {264, 1, 400, 28, 38},
    {265, 1, 400, 28, 38},
    {272, 8, 400, 28, 38},
    {274, 8, 400, 28, 38},
    {275, 6, 400, 28, 38},
    {284, 2, 400, 28, 38},
    {288, 4, 400, 28, 38},
    {306, 0, 401, 28, 38},
    {311, 7, 400, 28, 38},
    {312, 11, 400, 28, 38},
    {313, 11, 400, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_minagi[] = {
    {260, 1, 414, 28, 38},
    {261, 1, 415, 28, 38},
    {265, 2, 432, 28, 38},
    {266, 2, 433, 28, 38},
    {267, 2, 414, 28, 38},
    {268, 1, 415, 28, 38},
    {269, 2, 416, 28, 38},
    {270, 2, 417, 28, 38},
    {271, 2, 418, 28, 38},
    {272, 2, 419, 28, 38},
    {273, 2, 420, 28, 38},
    {274, 2, 421, 28, 38},
    {275, 2, 422, 28, 38},
    {276, 2, 423, 28, 38},
    {277, 2, 424, 28, 38},
    {301, 2, 467, 28, 38},
    {302, 2, 468, 28, 38},
    {304, 1, 469, 28, 38},
    {305, 1, 468, 28, 38},
    {306, 2, 425, 28, 38},
    {307, 2, 426, 28, 38},
    {308, 2, 427, 28, 38},
    {309, 2, 428, 28, 38},
    {310, 2, 440, 28, 38},
    {311, 2, 440, 28, 38},
    {316, 1, 442, 28, 38},
    {317, 1, 433, 28, 38},
    {318, 1, 434, 28, 38},
    {319, 2, 435, 28, 38},
    {320, 2, 443, 28, 38},
    {321, 2, 447, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_mio[] = {
    {253, 2, 446, 28, 38},
    {270, 2, 454, 28, 38},
    {300, 4, 400, 28, 38},
    {301, 4, 409, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_misaki[] = {
    {253, 1, 410, 28, 38},
    {265, 2, 408, 28, 38},
    {313, 2, 402, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_mishio[] = {
    {267, 3, 408, 28, 38},
    {271, 4, 403, 28, 38},
    {272, 4, 404, 28, 38},
    {282, 3, 408, 28, 38},
    {283, 3, 409, 28, 38},
    {311, 3, 417, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_misuzu[] = {
    {256, 3, 409, 28, 38},
    {257, 3, 410, 28, 38},
    {258, 3, 411, 28, 38},
    {305, 5, 427, 28, 38},
    {306, 5, 435, 28, 38},
    {310, 6, 443, 28, 38},
    {311, 6, 444, 28, 38},
    {312, 6, 445, 28, 38},
    {313, 3, 437, 28, 38},
    {314, 3, 439, 28, 38},
    {315, 3, 441, 28, 38},
    {317, 2, 427, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_mizuka[] = {
    {300, 3, 407, 28, 38},
    {301, 3, 438, 28, 38},
    {302, 3, 439, 28, 38},
    {313, 6, 402, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_mizukab[] = {
    {266, 9, 460, 28, 38},
    {267, 9, 461, 28, 38},
    {268, 9, 407, 28, 38},
    {269, 9, 409, 28, 38},
    {270, 9, 410, 28, 38},
    {271, 9, 411, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_nagamori[] = {
    {263, 1, 409, 28, 38},
    {278, 2, 409, 28, 38},
    {279, 2, 410, 28, 38},
    {280, 2, 410, 28, 38},
    {303, 7, 416, 28, 38},
    {304, 9, 401, 28, 38},
    {305, 11, 402, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_nanase[] = {
    {299, 1, 402, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_nayuki[] = {
    {259, 4, 409, 28, 38},
    {271, 2, 410, 28, 38},
    {280, 2, 402, 28, 38},
};
static constexpr FallbackSkillRule kFallbackSkills_sayuri[] = {
    {268, 3, 421, 28, 38},
    {299, 7, 404, 28, 38},
    {303, 6, 406, 28, 38},
    {304, 6, 407, 28, 38},
    {305, 6, 410, 28, 38},
};

static constexpr CharFallbackSkillTable kFallbackSkillTables[] = {
    {"akane", kFallbackSkills_akane, 9},
    {"akiko", kFallbackSkills_akiko, 6},
    {"ayu", kFallbackSkills_ayu, 3},
    {"exnanase", kFallbackSkills_exnanase, 5},
    {"ikumi", kFallbackSkills_ikumi, 3},
    {"kanna", kFallbackSkills_kanna, 7},
    {"kano", kFallbackSkills_kano, 1},
    {"mai", kFallbackSkills_mai, 14},
    {"makoto", kFallbackSkills_makoto, 1},
    {"mayu", kFallbackSkills_mayu, 15},
    {"minagi", kFallbackSkills_minagi, 31},
    {"mio", kFallbackSkills_mio, 4},
    {"misaki", kFallbackSkills_misaki, 3},
    {"mishio", kFallbackSkills_mishio, 6},
    {"misuzu", kFallbackSkills_misuzu, 12},
    {"mizuka", kFallbackSkills_mizuka, 4},
    {"mizukab", kFallbackSkills_mizukab, 6},
    {"nagamori", kFallbackSkills_nagamori, 7},
    {"nanase", kFallbackSkills_nanase, 1},
    {"nayuki", kFallbackSkills_nayuki, 3},
    {"sayuri", kFallbackSkills_sayuri, 5},
};

inline const FallbackSkillRule* find_fallback_skill_rule(const std::string& lower_name, int32_t move_pat_id) {
    for (const auto& t : kFallbackSkillTables) {
        if (lower_name == t.name) {
            for (int i = 0; i < t.count; ++i) {
                if (t.rules[i].move_pat_id == move_pat_id) return &t.rules[i];
            }
            return nullptr;
        }
    }
    return nullptr;
}

} // namespace efz
