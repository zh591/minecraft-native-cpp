#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

enum class TaskNodeStatus : uint8_t {
    PENDING = 0,
    ACTIVE = 1,
    DONE = 2,
    BLOCKED = 3
};

struct TaskTreeNode {
    int depth = 0;
    bool is_last_child = true;
    uint32_t branch_mask = 0; // bit d set if ancestor at depth d has more siblings below
    std::string title_zh;
    std::string action_zh;
    std::string progress_zh;
    TaskNodeStatus status = TaskNodeStatus::PENDING;
    float progress = 0.0f;
    float eta_sec = 0.0f;
    int item_id = 0;
    bool is_section = false;
};

struct TaskTreeSnapshot {
    bool active = false;
    std::string root_title_zh;
    std::string active_chain_zh;
    std::string live_action_zh;
    float total_eta_sec = 0.0f;
    int food_have = 0, food_target = 0;
    int blocks_have = 0, blocks_target = 0;
    int coal_have = 0, coal_target = 0;
    std::string budget_note_zh;
    std::vector<TaskTreeNode> nodes;
};

inline std::string format_eta_zh(float sec) {
    if (sec <= 0.5f) return u8"即将完成";
    int s = (int)std::ceil(sec);
    if (s < 60) return std::string(u8"约 ") + std::to_string(s) + u8"秒";
    int m = s / 60;
    int rs = s % 60;
    if (m < 60) {
        if (rs == 0) return std::string(u8"约 ") + std::to_string(m) + u8"分";
        return std::string(u8"约 ") + std::to_string(m) + u8"分" + std::to_string(rs) + u8"秒";
    }
    int h = m / 60;
    int rm = m % 60;
    return std::string(u8"约 ") + std::to_string(h) + u8"时" + std::to_string(rm) + u8"分";
}
