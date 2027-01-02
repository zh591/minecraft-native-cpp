#pragma once
// Meteor Client ("彗星端") Style Module System, ClickGUI, Settings Inspector & Right-Side HUD
#include "platform.hpp"
#include "font.hpp"
#include "settings.hpp"
#include "pathfinder.hpp"
#include "task_tree_types.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <functional>

enum class MeteorCat {
    COMBAT = 0,
    PLAYER,
    MOVEMENT,
    RENDER,
    WORLD,
    MISC,
    COUNT
};

enum class MeteorTab {
    MODULES = 0,
    PATHING = 1
};

enum class MeteorSetType {
    BOOL_T = 0,
    FLOAT_T,
    INT_T,
    ENUM_T
};

struct MeteorSetting {
    std::string key;
    std::string label;
    MeteorSetType type = MeteorSetType::BOOL_T;
    bool bval = false;
    bool bdef = false;
    float fval = 0.0f;
    float fdef = 0.0f;
    float fmin = 0.0f;
    float fmax = 1.0f;
    int ival = 0;
    int idef = 0;
    int imin = 0;
    int imax = 10;
    std::vector<std::string> enum_opts;
};

struct MeteorModule {
    std::string id;
    std::string zh_name;
    std::string en_name;
    std::string desc;
    MeteorCat cat = MeteorCat::MISC;
    bool enabled = false;
    int keybind = 0; // Win32 VK_* (0 = none)
    int default_key = 0;
    std::vector<MeteorSetting> settings;
    std::string hud_tag; // optional runtime suffix e.g. "4.2", "14"

    bool get_bool(const std::string& k, bool fb = false) const {
        for (const auto& s : settings) if (s.key == k) return s.bval;
        return fb;
    }
    float get_float(const std::string& k, float fb = 0.0f) const {
        for (const auto& s : settings) if (s.key == k) return s.fval;
        return fb;
    }
    int get_int(const std::string& k, int fb = 0) const {
        for (const auto& s : settings) if (s.key == k) return s.ival;
        return fb;
    }
    int get_enum(const std::string& k, int fb = 0) const {
        for (const auto& s : settings) if (s.key == k) return s.ival;
        return fb;
    }
    void set_bool(const std::string& k, bool v) {
        for (auto& s : settings) if (s.key == k) { s.bval = v; return; }
    }
    void set_float(const std::string& k, float v) {
        for (auto& s : settings) if (s.key == k) { s.fval = std::clamp(v, s.fmin, s.fmax); return; }
    }
    void set_int(const std::string& k, int v) {
        for (auto& s : settings) if (s.key == k) { s.ival = std::clamp(v, s.imin, s.imax); return; }
    }
    void reset_defaults() {
        keybind = default_key;
        for (auto& s : settings) {
            s.bval = s.bdef;
            s.fval = s.fdef;
            s.ival = s.idef;
        }
    }
};

struct MeteorColumn {
    std::string title;
    std::string zh_title;
    bool is_search = false;
    MeteorCat cat = MeteorCat::COMBAT;
    float x = 0.0f, y = 0.0f, w = 148.0f;
    bool collapsed = false;
    float scroll = 0.0f;
};

struct MeteorRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool hit(float px, float py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

class MeteorSystem {
public:
    bool gui_open = false;
    MeteorTab active_tab = MeteorTab::MODULES;

    // HUD & Theme preferences
    bool hud_arraylist = true;
    bool hud_rainbow = false;
    bool hud_coords = true;
    bool hud_watermark = true;
    bool show_task_hud = true; // Minimalist top-center "正在进行 · ..." pill (off = completely hidden)
    int theme_idx = 0; // 0: Meteor Purple, 1: Cyber Cyan, 2: Crimson Red, 3: Emerald Green
    float gui_scale = 1.0f;

    std::vector<MeteorModule> modules;
    std::vector<MeteorColumn> columns;
    int last_layout_w = 0, last_layout_h = 0;
    bool cols_user_moved = false;

    // Search & Settings Inspector state
    std::string search_text;
    bool search_focused = false;
    int settings_mod_idx = -1; // >=0 when right-click settings window is open
    bool binding_key = false;
    int dragging_slider_idx = -1;
    int dragging_col_idx = -1;
    float drag_off_x = 0.0f, drag_off_y = 0.0f;
    bool dragging_set_win = false;
    float set_win_x = 0.0f, set_win_y = 0.0f;
    bool set_win_pos_inited = false;
    float set_win_scroll = 0.0f;

    // Baritone & AltoClef UI state (Tab 2)
    std::string bar_x = "0", bar_y = "", bar_z = "0";
    int bar_focus = 0; // 0: none, 1: X, 2: Y, 3: Z
    std::string cmd_text = "get oak_log 16";
    bool cmd_focused = false;
    size_t cmd_cursor = std::string::npos;
    mutable float modules_scroll = 0.0f;
    mutable float tree_scroll = 0.0f;

    // Callbacks invoked on toggle or baritone actions
    std::function<void(MeteorModule&)> on_module_toggled;
    std::function<void(int, int, int, bool)> on_baritone_goto;
    std::function<void()> on_baritone_pause;
    std::function<void()> on_baritone_stop;
    std::function<void(const std::string&)> on_run_command;
    std::function<void()> on_open_item_picker;
    std::function<void()> on_trigger_shelter;
    std::function<std::vector<std::string>()> on_get_task_tree;
    std::function<TaskTreeSnapshot()> on_get_task_snapshot;
    std::function<void(float, float, float, int)> on_draw_item_icon;
    std::function<void(const std::string&)> on_chat_feedback;
    std::string picked_item_label;

    void accent_rgb(float& r, float& g, float& b, float rainbow_phase = 0.0f) const {
        if (hud_rainbow && rainbow_phase > 0.001f) {
            float h = std::fmod(rainbow_phase, 1.0f);
            float h6 = h * 6.0f;
            int sec = (int)h6 % 6;
            float f = h6 - std::floor(h6);
            float q = 1.0f - f;
            switch (sec) {
                case 0: r = 1.0f; g = f;    b = 0.25f; return;
                case 1: r = q;    g = 1.0f; b = 0.25f; return;
                case 2: r = 0.25f; g = 1.0f; b = f;    return;
                case 3: r = 0.25f; g = q;   b = 1.0f;  return;
                case 4: r = f;    g = 0.25f; b = 1.0f; return;
                default: r = 1.0f; g = 0.25f; b = q;   return;
            }
        }
        switch (theme_idx) {
            case 1: r = 0.16f; g = 0.78f; b = 0.94f; break; // Cyber Cyan
            case 2: r = 0.88f; g = 0.24f; b = 0.32f; break; // Crimson
            case 3: r = 0.18f; g = 0.80f; b = 0.44f; break; // Emerald
            default: r = 0.57f; g = 0.24f; b = 0.89f; break; // Meteor Purple (#913DE2)
        }
    }

    static std::string vk_name(int vk) {
        if (vk <= 0) return u8"无";
        if (vk >= 'A' && vk <= 'Z') return std::string(1, (char)vk);
        if (vk >= '0' && vk <= '9') return std::string(1, (char)vk);
        if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
        switch (vk) {
            case VK_RSHIFT: return "RShift";
            case VK_LSHIFT: return "LShift";
            case VK_CONTROL: case VK_LCONTROL: return "LCtrl";
            case VK_RCONTROL: return "RCtrl";
            case VK_MENU: return "Alt";
            case VK_SPACE: return "Space";
            case VK_TAB: return "Tab";
            case VK_CAPITAL: return "Caps";
            case VK_OEM_3: return "`";
            case VK_INSERT: return "Ins";
            case VK_DELETE: return "Del";
            default: return "Key" + std::to_string(vk);
        }
    }

    MeteorModule* find(const std::string& id) {
        for (auto& m : modules) if (m.id == id) return &m;
        return nullptr;
    }
    const MeteorModule* find(const std::string& id) const {
        for (const auto& m : modules) if (m.id == id) return &m;
        return nullptr;
    }
    bool is_on(const std::string& id) const {
        const MeteorModule* m = find(id);
        return m && m->enabled;
    }

    static MeteorSetting bset(const std::string& k, const std::string& lbl, bool def) {
        MeteorSetting s; s.key = k; s.label = lbl; s.type = MeteorSetType::BOOL_T;
        s.bval = s.bdef = def; return s;
    }
    static MeteorSetting fset(const std::string& k, const std::string& lbl, float def, float mn, float mx) {
        MeteorSetting s; s.key = k; s.label = lbl; s.type = MeteorSetType::FLOAT_T;
        s.fval = s.fdef = def; s.fmin = mn; s.fmax = mx; return s;
    }
    static MeteorSetting iset(const std::string& k, const std::string& lbl, int def, int mn, int mx) {
        MeteorSetting s; s.key = k; s.label = lbl; s.type = MeteorSetType::INT_T;
        s.ival = s.idef = def; s.imin = mn; s.imax = mx; return s;
    }
    static MeteorSetting eset(const std::string& k, const std::string& lbl, int def, std::vector<std::string> opts) {
        MeteorSetting s; s.key = k; s.label = lbl; s.type = MeteorSetType::ENUM_T;
        s.ival = s.idef = def; s.imin = 0; s.imax = std::max(0, (int)opts.size() - 1);
        s.enum_opts = std::move(opts); return s;
    }

    void init_defaults() {
        modules.clear();
        auto add = [&](std::string id, std::string zh, std::string en, std::string desc, MeteorCat cat, int key,
                       std::vector<MeteorSetting> sets) {
            MeteorModule m;
            m.id = std::move(id); m.zh_name = std::move(zh); m.en_name = std::move(en);
            m.desc = std::move(desc); m.cat = cat; m.enabled = false;
            m.keybind = m.default_key = key; m.settings = std::move(sets);
            modules.push_back(std::move(m));
        };

        // --- COMBAT ---
        add("killaura", u8"杀戮光环", "KillAura", u8"自动攻击范围内的实体，支持冷却与转头控制", MeteorCat::COMBAT, 0, {
            fset("range", u8"攻击距离", 3.4f, 2.0f, 6.0f),
            eset("priority", u8"优先目标", 0, {u8"最近距离", u8"最低血量", u8"视角中心"}),
            bset("players", u8"攻击玩家", true),
            bset("mobs", u8"攻击敌对生物", true),
            bset("animals", u8"攻击动物", false),
            bset("rotate", u8"自动转向目标", true),
            bset("cooldown", u8"等待攻击冷却", true),
            bset("auto_switch", u8"自动切换武器", false)
        });
        add("autoweapon", u8"自动武器", "AutoWeapon", u8"攻击实体时自动切换至伤害最高的剑/斧", MeteorCat::COMBAT, 0, {
            bset("prefer_axe", u8"破盾优先用斧", false),
            bset("swap_back", u8"仅在攻击时切换", false)
        });
        add("autototem", u8"自动图腾", "AutoTotem", u8"快捷栏/背包有不死图腾时自动补充到副手", MeteorCat::COMBAT, 0, {
            eset("mode", u8"模式", 0, {u8"智能低血", u8"始终保持"}),
            fset("health", u8"触发血量", 10.0f, 2.0f, 20.0f)
        });
        add("criticals", u8"暴击", "Criticals", u8"地面攻击时自动微跳触发原版暴击伤害", MeteorCat::COMBAT, 0, {
            eset("mode", u8"暴击方式", 0, {u8"小跳(兼容Grim)", u8"发包微浮空"}),
            bset("mobs_only", u8"仅对生物生效", false)
        });
        add("bowaimbot", u8"弓箭自瞄", "BowAimbot", u8"拉弓时自动预测弹道下坠与目标移动", MeteorCat::COMBAT, 0, {
            fset("range", u8"瞄准距离", 48.0f, 10.0f, 96.0f),
            bset("predict", u8"预判移动轨迹", true)
        });
        add("trigger", u8"触发器", "Trigger", u8"准星瞄准到实体且冷却完毕时自动挥刀", MeteorCat::COMBAT, 0, {
            fset("range", u8"触发距离", 3.2f, 2.0f, 5.0f),
            bset("players", u8"触发玩家", true),
            bset("mobs", u8"触发生物", true)
        });
        add("velocity", u8"反击退", "Velocity", u8"按比例削减受击击退速度 (0%=完全无击退)", MeteorCat::COMBAT, 0, {
            fset("horiz", u8"水平击退倍率", 0.0f, 0.0f, 1.0f),
            fset("vert", u8"垂直击退倍率", 0.0f, 0.0f, 1.0f)
        });
        add("arrowdodge", u8"自动躲箭", "ArrowDodge", u8"预测来袭箭矢/弹射物轨迹并自动横向闪避", MeteorCat::COMBAT, 0, {
            fset("range", u8"预警距离", 24.0f, 10.0f, 40.0f),
            bset("sprint", u8"疾跑闪避", true)
        });
        add("mobpredict", u8"怪物轨迹预测", "MobPredict", u8"纯规则物理推演僵尸/骷髅/苦力怕未来轨迹、预判放箭与寻路避险", MeteorCat::COMBAT, 0, {
            fset("horizon", u8"预测时长(秒)", 6.0f, 2.0f, 12.0f),
            bset("render_paths", u8"3D预测轨迹线", true),
            bset("pre_dodge", u8"小白拉弓提前闪避", true),
            bset("path_avoid", u8"寻路提前避开交汇点", true)
        });

        // --- PLAYER ---
        add("autoeat", u8"自动进食", "AutoEat", u8"饥饿值或生命较低时自动切换到食物并食用", MeteorCat::PLAYER, 0, {
            iset("hunger", u8"饥饿触发阈值", 14, 1, 19),
            fset("min_hp", u8"低血触发线", 12.0f, 2.0f, 20.0f),
            bset("pause_baritone", u8"进食时暂停寻路", false)
        });
        add("autotool", u8"自动工具", "AutoTool", u8"手动挖掘方块时自动切换到快捷栏最快的工具", MeteorCat::PLAYER, 0, {
            bset("prefer_silk", u8"避开低效工具", true),
            bset("silent", u8"同步服务端切换", true)
        });
        add("autoreplenish", u8"自动补货", "AutoReplenish", u8"手中堆叠物品快用完时自动从背包同物品补满", MeteorCat::PLAYER, 0, {
            iset("threshold", u8"剩余补货阈值", 8, 1, 32),
            bset("offhand", u8"同时补充副手", true)
        });
        add("speedmine", u8"速度开采", "SpeedMine", u8"提高本地挖掘倍率并消除连续挖掘停顿", MeteorCat::PLAYER, 0, {
            fset("multiplier", u8"挖掘倍率", 1.35f, 1.0f, 3.0f),
            bset("no_delay", u8"无连续挖掘冷却", true)
        });
        add("reach", u8"长臂猿", "Reach", u8"延伸方块交互与攻击距离", MeteorCat::PLAYER, 0, {
            fset("block_reach", u8"方块交互距离", 5.5f, 4.5f, 8.0f),
            fset("entity_reach", u8"攻击扩展距离", 4.0f, 3.0f, 6.0f)
        });
        add("nofall", u8"无摔伤", "NoFall", u8"高空坠落即将落地时发送防摔落包", MeteorCat::PLAYER, 0, {
            eset("mode", u8"模式", 0, {u8"发包(OnGround)", u8"桶/缓冲模式"}),
            fset("min_fall", u8"最小触发落差", 3.2f, 2.5f, 10.0f)
        });
        add("autorespawn", u8"自动重生", "AutoRespawn", u8"死亡界面弹出后自动点击重生", MeteorCat::PLAYER, 0, {
            fset("delay", u8"延迟(秒)", 0.3f, 0.0f, 5.0f)
        });

        // --- MOVEMENT ---
        add("autosprint", u8"自动疾跑", "AutoSprint", u8"前进时无需双击 W 或按住 Ctrl 自动疾跑", MeteorCat::MOVEMENT, 0, {
            bset("keep_sprint", u8"饥饿低于7仍尝试", false)
        });
        add("safewalk", u8"安全行走", "SafeWalk", u8"走到方块边缘时自动防跌落 (无需按住潜行)", MeteorCat::MOVEMENT, 0, {
            bset("air_only", u8"仅高空悬崖触发", false)
        });
        add("step", u8"步高", "Step", u8"不跳跃直接走上指定高度的台阶或方块", MeteorCat::MOVEMENT, 0, {
            fset("height", u8"最大跨步高度", 1.1f, 0.6f, 2.5f)
        });
        add("flight", u8"飞行", "Flight", u8"在生存模式强制启用自由飞行并可调节速度", MeteorCat::MOVEMENT, 0, {
            fset("speed", u8"飞行速度倍率", 1.0f, 0.3f, 4.0f),
            bset("anti_kick", u8"防踢微降", true)
        });
        add("speed", u8"加速", "Speed", u8"提高地面与空中移动速度倍率", MeteorCat::MOVEMENT, 0, {
            eset("mode", u8"模式", 0, {u8"原版倍率", u8"连跳(Strafe)"}),
            fset("factor", u8"速度倍率", 1.35f, 1.0f, 3.0f)
        });
        add("highjump", u8"高跳", "HighJump", u8"提升跳跃高度倍率", MeteorCat::MOVEMENT, 0, {
            fset("multiplier", u8"跳跃倍率", 1.35f, 1.0f, 3.0f)
        });
        add("jesus", u8"水上行走", "Jesus", u8"将水面视为可行走表面，并自动浮出深水", MeteorCat::MOVEMENT, 0, {
            bset("auto_float", u8"水中自动上浮", true)
        });
        add("autowalk", u8"自动行走", "AutoWalk", u8"解放双手持续向前行走", MeteorCat::MOVEMENT, 0, {
            bset("jump", u8"遇阻自动跳跃", true)
        });
        add("parkour", u8"自动跑酷", "Parkour", u8"人工走到方块悬崖边缘时自动起跳跨过沟壑", MeteorCat::MOVEMENT, 0, {
            bset("sprint_only", u8"仅疾跑时起跳", false)
        });
        add("mobavoid", u8"自动避怪", "MobAvoid", u8"靠近僵尸/苦力怕等敌对生物时自动绕行或拉远回避", MeteorCat::MOVEMENT, 0, {
            fset("mob_dist", u8"普通怪回避距离", 4.0f, 2.5f, 8.0f),
            fset("creeper_dist", u8"苦力怕警戒距离", 6.0f, 4.0f, 10.0f),
            bset("replan", u8"自动重新绕路", true)
        });

        // --- RENDER ---
        add("freecam", u8"灵魂出窍", "Freecam", u8"视角脱离本体自由飞行，左键选点前往/右键前往并返回", MeteorCat::RENDER, 'U', {
            fset("speed", u8"飞行速度(格/秒)", 14.0f, 4.0f, 40.0f),
            bset("render_self", u8"渲染本体 3D 模型", true),
            bset("ray_box", u8"高亮瞄准方块框", true)
        });
        add("fullbright", u8"全亮", "Fullbright", u8"移除夜晚与洞穴黑暗阴影，清晰视物", MeteorCat::RENDER, 0, {
            bset("gamma_boost", u8"最大亮度增强", true)
        });
        add("esp", u8"透视实体", "ESP", u8"在 3D 空间绘制玩家、生物与掉落物边框", MeteorCat::RENDER, 0, {
            bset("players", u8"显示玩家(青色)", true),
            bset("hostile", u8"显示敌对(红色)", true),
            bset("passive", u8"显示中立(绿色)", true),
            bset("items", u8"显示掉落物(黄色)", true),
            bset("through_walls", u8"穿墙透视渲染", true)
        });
        add("tracers", u8"追踪线", "Tracers", u8"从屏幕中心向附近玩家和怪物绘制追踪射线", MeteorCat::RENDER, 0, {
            bset("players", u8"追踪玩家", true),
            bset("hostile", u8"追踪敌对生物", true),
            fset("max_dist", u8"最大追踪距离", 64.0f, 16.0f, 128.0f)
        });
        add("xray", u8"矿透", "XRay", u8"仅显示矿石、宝箱、刷怪笼等高价值方块", MeteorCat::RENDER, 0, {
            bset("ores", u8"显示矿石与矿物块", true),
            bset("storage", u8"显示箱子与容器", true),
            bset("fluids", u8"显示岩浆与水源", false)
        });
        add("storageesp", u8"存储透视", "StorageESP", u8"穿墙高亮箱子、末影箱、潜影盒、熔炉与刷怪笼", MeteorCat::RENDER, 0, {
            iset("radius", u8"扫描半径(格)", 48, 16, 96),
            bset("through_walls", u8"穿墙绘制线框", true)
        });
        add("nametags", u8"姓名标签", "Nametags", u8"显示更清晰、支持更远距离的实体头顶名字", MeteorCat::RENDER, 0, {
            fset("scale", u8"标签缩放倍率", 1.25f, 0.8f, 2.5f)
        });
        add("timechanger", u8"时间改变", "TimeChanger", u8"仅在客户端本地自定义天空昼夜时间", MeteorCat::RENDER, 0, {
            iset("time", u8"目标时间(0-24000)", 6000, 0, 24000)
        });
        add("zoom", u8"缩放视角", "Zoom", u8"大幅缩小 FOV 视野实现望远镜效果", MeteorCat::RENDER, 'C', {
            fset("fov", u8"缩放视角 FOV", 22.0f, 10.0f, 50.0f)
        });

        // --- WORLD ---
        add("scaffold", u8"脚手架", "Scaffold", u8"行走或腾空时自动在脚下放置快捷栏中的方块", MeteorCat::WORLD, 0, {
            bset("rotate", u8"向脚下转头", true),
            bset("tower", u8"按住空格自动垫高", true)
        });
        add("nuker", u8"范围挖掘", "Nuker", u8"创造/快速模式自动破坏身边范围内的非基岩方块", MeteorCat::WORLD, 0, {
            iset("radius", u8"挖掘半径", 2, 1, 4),
            bset("flatten", u8"仅挖脚面以上(平地)", true)
        });
        add("timer", u8"变速齿轮", "Timer", u8"调整客户端游戏刻运行倍率", MeteorCat::WORLD, 0, {
            fset("speed", u8"时间倍率", 1.25f, 0.2f, 4.0f)
        });
        add("clicktp", u8"点击传送", "ClickTP", u8"右击远处方块尝试发送步进移动包到达目标", MeteorCat::WORLD, 0, {
            fset("max_dist", u8"最大探测距离", 40.0f, 5.0f, 100.0f)
        });
        add("baritone", u8"自动寻路", "Baritone", u8"基于原版物理与 A* 寻路的自动跑跳、绕障、避怪、水面游泳与超视距赶路", MeteorCat::WORLD, 0, {
            bset("break_blocks", u8"允许挖掘方块", false),
            bset("place_blocks", u8"允许垫方块/搭路", false),
            bset("parkour", u8"允许跑酷跳跃", true),
            bset("sprint", u8"允许自动疾跑", true),
            bset("sprint_jump", u8"允许平地跑跳", true),
            bset("avoid_hazards", u8"避开岩浆/仙人掌", true),
            bset("avoid_mobs", u8"避开怪物与躲箭", true),
            bset("render_path", u8"显示 3D 寻路路径", true)
        });
        add("altoclef", u8"自动生存赶路", "AltoClef", u8"空手筹备+50%食物、沿途打猎、砍树做炉烤肉、危险/夜晚自动围方块避险", MeteorCat::WORLD, 0, {
            bset("auto_food", u8"自动筹备食物", true),
            bset("hunt_on_way", u8"沿途打猎补肉", true),
            bset("auto_smelt", u8"自动砍树做炉烤肉", true),
            bset("emergency_box", u8"低血量快速围掩体", true),
            bset("night_shelter", u8"夜晚自动搭掩体", false),
            iset("food_reserve_pct", u8"食物额外备用(%)", 50, 0, 150)
        });

        // --- MISC ---
        add("antiafk", u8"反挂机", "AntiAFK", u8"定期轻微转头/跳跃/挥手防止被服务器踢出", MeteorCat::MISC, 0, {
            fset("interval", u8"动作间隔(秒)", 8.0f, 2.0f, 30.0f),
            bset("jump", u8"偶尔跳跃", true)
        });
        add("autolog", u8"低血量退出", "AutoLog", u8"血量低于设定值时自动断开服务器连接保命", MeteorCat::MISC, 0, {
            fset("health", u8"断开血量阈值", 5.0f, 1.0f, 18.0f)
        });
        add("betterchat", u8"更好的聊天", "BetterChat", u8"显示聊天时间戳并拦截重复消息刷屏", MeteorCat::MISC, 0, {
            bset("timestamps", u8"显示时间戳", true)
        });
        add("autocommand", u8"快捷指令", "AutoCommand", u8"开启时向服务器发送快捷预设指令 (如 /home)", MeteorCat::MISC, 0, {
            bset("home_on_toggle", u8"开启时执行 /spawn", true)
        });

        layout_columns(1280, 720, true);
    }

    void layout_columns(int win_w, int win_h, bool force = false) {
        if (columns.empty() || force || (!cols_user_moved && (win_w != last_layout_w || win_h != last_layout_h))) {
            std::vector<bool> prev_col;
            if (!force && columns.size() == 7) {
                for (const auto& c : columns) prev_col.push_back(c.collapsed);
            }
            bool big = (win_w >= 1400 || win_h >= 820);
            float margin = big ? 20.0f : 14.0f;
            float top_y = big ? 60.0f : 52.0f;
            float gap = big ? 10.0f : 8.0f;
            float avail = (float)win_w - margin * 2.0f;
            float max_cw = big ? 236.0f : 172.0f;
            float cw = std::floor(std::min(max_cw, (avail - gap * 6.0f) / 7.0f));
            cw = std::max(118.0f, cw);
            float total_w = 7.0f * cw + 6.0f * gap;
            float start_x = std::floor(((float)win_w - total_w) * 0.5f);
            columns.clear();
            const char* titles[7] = { "Combat", "Player", "Movement", "Render", "World", "Misc", "Search" };
            const char* zhs[7] = { u8"战斗 Combat", u8"玩家 Player", u8"移动 Movement", u8"渲染 Render", u8"世界 World", u8"杂项 Misc", u8"搜索 Search" };
            for (int i = 0; i < 7; i++) {
                MeteorColumn c;
                c.title = titles[i];
                c.zh_title = zhs[i];
                c.is_search = (i == 6);
                c.cat = (i < 6) ? (MeteorCat)i : MeteorCat::COMBAT;
                c.x = start_x + i * (cw + gap);
                c.y = top_y;
                c.w = cw;
                c.collapsed = (i < (int)prev_col.size()) ? prev_col[i] : false;
                columns.push_back(c);
            }
            last_layout_w = win_w;
            last_layout_h = win_h;
        }
        if (!set_win_pos_inited) {
            set_win_x = std::floor(((float)win_w - 360.0f) * 0.5f);
            set_win_y = std::floor(((float)win_h - 400.0f) * 0.5f);
            set_win_pos_inited = true;
        }
    }

    static float col_hdr_h(int win_w, int win_h) { return (win_w >= 1400 || win_h >= 820) ? 36.0f : 30.0f; }
    static float col_row_h(int win_w, int win_h) { return (win_w >= 1400 || win_h >= 820) ? 32.0f : 28.0f; }
    static float col_search_h(int win_w, int win_h) { return (win_w >= 1400 || win_h >= 820) ? 34.0f : 28.0f; }

    void sync_from_settings(const Settings& cfg) {
        if (auto* m = find("baritone")) {
            m->set_bool("break_blocks", cfg.baritone_break);
            m->set_bool("place_blocks", cfg.baritone_place);
            m->set_bool("parkour", cfg.baritone_parkour);
            m->set_bool("sprint", cfg.baritone_sprint);
            m->set_bool("sprint_jump", cfg.baritone_sprint_jump);
            m->set_bool("avoid_hazards", cfg.baritone_avoid_hazards);
            m->set_bool("avoid_mobs", cfg.baritone_avoid_mobs);
            m->set_bool("render_path", cfg.baritone_render_path);
        }
        if (auto* m = find("freecam")) {
            m->set_float("speed", cfg.freecam_speed);
        }
        if (auto* m = find("fullbright")) {
            m->enabled = cfg.bright_lighting;
        }
    }

    void sync_to_settings(Settings& cfg) const {
        if (const auto* m = find("baritone")) {
            cfg.baritone_break = m->get_bool("break_blocks", cfg.baritone_break);
            cfg.baritone_place = m->get_bool("place_blocks", cfg.baritone_place);
            cfg.baritone_parkour = m->get_bool("parkour", cfg.baritone_parkour);
            cfg.baritone_sprint = m->get_bool("sprint", cfg.baritone_sprint);
            cfg.baritone_sprint_jump = m->get_bool("sprint_jump", cfg.baritone_sprint_jump);
            cfg.baritone_avoid_hazards = m->get_bool("avoid_hazards", cfg.baritone_avoid_hazards);
            cfg.baritone_avoid_mobs = m->get_bool("avoid_mobs", cfg.baritone_avoid_mobs);
            cfg.baritone_render_path = m->get_bool("render_path", cfg.baritone_render_path);
        }
        if (const auto* m = find("freecam")) {
            cfg.freecam_speed = std::clamp(m->get_float("speed", cfg.freecam_speed), 4.0f, 40.0f);
        }
        if (const auto* m = find("fullbright")) {
            cfg.bright_lighting = m->enabled;
        }
    }

    void save_config(const std::string& path = "meteor_config.txt") const {
        std::ofstream f(path);
        if (!f) return;
        f << "hud_arraylist=" << (hud_arraylist ? 1 : 0) << "\n";
        f << "hud_rainbow=" << (hud_rainbow ? 1 : 0) << "\n";
        f << "hud_coords=" << (hud_coords ? 1 : 0) << "\n";
        f << "hud_watermark=" << (hud_watermark ? 1 : 0) << "\n";
        f << "show_task_hud=" << (show_task_hud ? 1 : 0) << "\n";
        f << "theme_idx=" << theme_idx << "\n";
        for (const auto& m : modules) {
            f << "mod." << m.id << ".en=" << (m.enabled ? 1 : 0) << "\n";
            f << "mod." << m.id << ".key=" << m.keybind << "\n";
            for (const auto& s : m.settings) {
                if (s.type == MeteorSetType::BOOL_T) f << "set." << m.id << "." << s.key << "=" << (s.bval ? 1 : 0) << "\n";
                else if (s.type == MeteorSetType::FLOAT_T) f << "set." << m.id << "." << s.key << "=" << s.fval << "\n";
                else f << "set." << m.id << "." << s.key << "=" << s.ival << "\n";
            }
        }
    }

    void load_config(const std::string& path = "meteor_config.txt") {
        std::ifstream f(path);
        if (!f) return;
        std::string line;
        while (std::getline(f, line)) {
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            try {
                if (k == "hud_arraylist") hud_arraylist = (std::stoi(v) != 0);
                else if (k == "hud_rainbow") hud_rainbow = (std::stoi(v) != 0);
                else if (k == "hud_coords") hud_coords = (std::stoi(v) != 0);
                else if (k == "hud_watermark") hud_watermark = (std::stoi(v) != 0);
                else if (k == "show_task_hud") show_task_hud = (std::stoi(v) != 0);
                else if (k == "theme_idx") theme_idx = std::clamp(std::stoi(v), 0, 3);
                else if (k.rfind("mod.", 0) == 0) {
                    size_t d = k.rfind('.');
                    if (d > 4) {
                        std::string mid = k.substr(4, d - 4);
                        std::string prop = k.substr(d + 1);
                        if (auto* m = find(mid)) {
                            // Combat/movement/world cheat modules always remain safe on startup;
                            // keybinds and Render/HUD preferences restore cleanly.
                            if (prop == "key") m->keybind = std::stoi(v);
                            else if (prop == "en" && (m->cat == MeteorCat::RENDER || m->id == "autosprint")) {
                                if (m->id != "freecam") m->enabled = (std::stoi(v) != 0);
                            }
                        }
                    }
                } else if (k.rfind("set.", 0) == 0) {
                    size_t d = k.rfind('.');
                    if (d > 4) {
                        std::string mid = k.substr(4, d - 4);
                        std::string sk = k.substr(d + 1);
                        if (auto* m = find(mid)) {
                            for (auto& s : m->settings) {
                                if (s.key == sk) {
                                    if (s.type == MeteorSetType::BOOL_T) s.bval = (std::stoi(v) != 0);
                                    else if (s.type == MeteorSetType::FLOAT_T) s.fval = std::clamp(std::stof(v), s.fmin, s.fmax);
                                    else s.ival = std::clamp(std::stoi(v), s.imin, s.imax);
                                    break;
                                }
                            }
                        }
                    }
                }
            } catch (...) {}
        }
    }

    void toggle_module(MeteorModule& m) {
        m.enabled = !m.enabled;
        if (on_module_toggled) on_module_toggled(m);
        save_config();
    }

    static bool matches_search(const MeteorModule& m, const std::string& q) {
        if (q.empty()) return false;
        auto lower = [](std::string s) {
            for (char& c : s) c = (char)std::tolower((unsigned char)c);
            return s;
        };
        std::string ql = lower(q);
        if (lower(m.en_name).find(ql) != std::string::npos) return true;
        if (lower(m.id).find(ql) != std::string::npos) return true;
        if (m.zh_name.find(q) != std::string::npos) return true;
        return false;
    }

    static constexpr float HDR_H = 28.0f;
    static constexpr float ROW_H = 24.0f;
    static constexpr float SEARCH_H = 26.0f;

    // ---- Top Bar Rects: [ 功能开关 ]  [ 像素 × ]  [ 寻路与任务 ] ----
    static MeteorRect get_close_rect(int win_w, int win_h) {
        float sz = std::clamp(std::min((float)win_w, (float)win_h) * 0.062f, 34.0f, 52.0f);
        return { std::floor(((float)win_w - sz) * 0.5f), 8.0f, sz, sz };
    }

    static float calc_text_scale(int win_h) {
        if (win_h >= 1000) return 3.0f;
        if (win_h >= 540) return 2.0f;
        return 1.5f;
    }

    std::vector<MeteorRect> get_top_tab_rects(int win_w, int win_h = 720, bool touch_mode = false) const {
        if (touch_mode) {
            MeteorRect cl = get_close_rect(win_w, win_h);
            float th = cl.h;
            float tw = std::clamp((float)win_w * 0.16f, 130.0f, 220.0f);
            float gap = 10.0f;
            std::vector<MeteorRect> r(2);
            r[0] = { std::floor(cl.x - gap - tw), cl.y, tw, th };
            r[1] = { std::floor(cl.x + cl.w + gap), cl.y, tw, th };
            return r;
        }
        float th = (win_w >= 1400 || win_h >= 820) ? 40.0f : 34.0f;
        float tw = std::clamp((float)win_w * 0.14f, 140.0f, 220.0f);
        float gap = 10.0f;
        float sx = std::floor(((float)win_w - (tw * 2.0f + gap)) * 0.5f);
        std::vector<MeteorRect> r(2);
        r[0] = { sx, 8.0f, tw, th };
        r[1] = { sx + tw + gap, 8.0f, tw, th };
        return r;
    }

    std::vector<int> get_col_module_indices(const MeteorColumn& col) const {
        std::vector<int> idxs;
        for (size_t i = 0; i < modules.size(); i++) {
            if (col.is_search) {
                if (matches_search(modules[i], search_text)) idxs.push_back((int)i);
            } else if (modules[i].cat == col.cat) {
                idxs.push_back((int)i);
            }
        }
        return idxs;
    }

    // ---- Right-Side Active Module ArrayList & Info HUD ----
    void draw_hud(UIRenderer& ui, int win_w, int win_h,
                  const Player& player, const FreecamState& fc, const BaritonePathfinder& bar,
                  float fps, double horiz_bps, float anim_time, bool touch_mode = false) const {
        float ar, ag, ab;
        accent_rgb(ar, ag, ab, hud_rainbow ? anim_time * 0.18f : 0.0f);
        const float sc = 1.6f;

        // 1. Watermark at top-left (only when HUD is not crowded by F3)
        // Rendered cleanly at bottom-right / top-right so it never clashes with top-left F3 debug text.

        // 2. Right-side Active Modules ArrayList (top-right cascading downwards)
        if (hud_arraylist) {
            struct Entry { std::string name; std::string tag; float w; float h; };
            std::vector<Entry> list;
            for (const auto& m : modules) {
                if (!m.enabled) continue;
                std::string t = m.hud_tag;
                if (m.id == "baritone" && bar.is_running()) {
                    if (bar.paused) {
                        t = u8"已暂停";
                    } else {
                        std::string eta_s = bar.format_eta_short();
                        if (bar.is_partial) {
                            int rem_d = (int)std::round(std::hypot((double)bar.goal_x + 0.5 - player.x, (double)bar.goal_z + 0.5 - player.z));
                            t = std::string(u8"距目标 ") + std::to_string(rem_d) + u8"格";
                        } else {
                            t = std::string(u8"剩余 ") + std::to_string((int)(bar.path.size() > bar.cur_idx ? bar.path.size() - bar.cur_idx : 0)) + u8" 步";
                        }
                        if (!eta_s.empty()) t += " · " + eta_s;
                    }
                } else if (m.id == "freecam") {
                    t = std::to_string((int)std::round(m.get_float("speed", 14.0f)));
                } else if (m.id == "killaura") {
                    char buf[16]; snprintf(buf, sizeof(buf), "%.1f", m.get_float("range", 3.4f));
                    t = buf;
                } else if (m.id == "speed") {
                    char buf[16]; snprintf(buf, sizeof(buf), "%.2fx", m.get_float("factor", 1.35f));
                    t = buf;
                } else if (m.id == "timer") {
                    char buf[16]; snprintf(buf, sizeof(buf), "%.2fx", m.get_float("speed", 1.25f));
                    t = buf;
                } else if (m.id == "step") {
                    char buf[16]; snprintf(buf, sizeof(buf), "%.1f", m.get_float("height", 1.1f));
                    t = buf;
                }
                std::string full = m.zh_name + (t.empty() ? "" : (" [" + t + "]"));
                float w = ui.text_width(full, sc) + 14.0f;
                list.push_back({ m.zh_name, t, w, 20.0f });
            }
            std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
                return a.w > b.w;
            });

            float y = touch_mode ? (hud_coords ? 104.0f : 76.0f) : 8.0f;
            float right_x = (float)win_w - 6.0f;
            for (size_t i = 0; i < list.size(); i++) {
                float cr, cg, cb;
                accent_rgb(cr, cg, cb, hud_rainbow ? (anim_time * 0.22f + (float)i * 0.06f) : 0.0f);
                const auto& e = list[i];
                float bx = std::floor(right_x - e.w);
                ui.draw_rect(bx, y, e.w - 3.0f, e.h, 0.05f, 0.06f, 0.09f, 0.72f);
                ui.draw_rect(right_x - 3.0f, y, 3.0f, e.h, cr, cg, cb, 0.96f);
                ui.draw_string(e.name, bx + 6.0f, y + 4.0f, sc, 0.95f, 0.96f, 1.0f, 1.0f, true);
                if (!e.tag.empty()) {
                    float nw = ui.text_width(e.name + " ", sc);
                    ui.draw_string("[" + e.tag + "]", bx + 6.0f + nw, y + 4.0f, sc, 0.65f, 0.70f, 0.78f, 1.0f, true);
                }
                y += e.h;
            }
        }

        // 3. Bottom-right compact status box (Meteor branding + XYZ + Speed + FPS)
        if (hud_coords) {
            char buf[160];
            snprintf(buf, sizeof(buf), "XYZ: %.1f / %.1f / %.1f  |  %.2f b/s  |  %d FPS",
                     player.x, player.y, player.z, horiz_bps, (int)std::round(fps));
            std::string line1 = buf;
            float tw = ui.text_width(line1, 1.5f) + 16.0f;
            float bx = std::floor((float)win_w - tw - 8.0f);
            float by = touch_mode ? 76.0f : ((float)win_h - 28.0f);
            ui.draw_rect(bx, by, tw, 22.0f, 0.05f, 0.06f, 0.09f, 0.72f);
            ui.draw_rect(bx, by, 3.0f, 22.0f, ar, ag, ab, 0.95f);
            ui.draw_string(line1, bx + 8.0f, by + 5.0f, 1.5f, 0.90f, 0.92f, 0.96f, 1.0f, true);

            if (hud_watermark && !touch_mode) {
                std::string wm = std::string(u8"彗星端 Meteor ") + mc_proto::VERSION_NAME;
                float wmw = ui.text_width(wm, 1.5f) + 14.0f;
                float wmx = std::floor((float)win_w - wmw - 8.0f);
                ui.draw_rect(wmx, by - 22.0f, wmw, 20.0f, 0.05f, 0.06f, 0.09f, 0.72f);
                ui.draw_rect(wmx, by - 22.0f, 3.0f, 20.0f, ar, ag, ab, 0.95f);
                ui.draw_string(wm, wmx + 8.0f, by - 18.0f, 1.5f, ar, ag, ab, 1.0f, true);
            }
        }

        // 4. Freecam / Baritone compact top-center hint pill (only while actively running & ClickGUI is closed)
        // (Removed: duplicate banner. The single status banner is drawn in hud_and_inventory.cpp.)
    }

    static size_t prev_utf8_off(const std::string& s, size_t pos) {
        if (pos > s.size()) pos = s.size();
        if (pos == 0) return 0;
        pos--;
        while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80) pos--;
        return pos;
    }

    static size_t next_utf8_off(const std::string& s, size_t pos) {
        if (pos >= s.size()) return s.size();
        pos++;
        while (pos < s.size() && ((unsigned char)s[pos] & 0xC0) == 0x80) pos++;
        return pos;
    }

    static void append_cp_utf8(std::string& s, uint32_t cp) {
        if (cp < 0x80) s += (char)cp;
        else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
    }

    // ---- Helper: draw crisp pixel-art '×' close icon ----
    static void draw_pixel_close(UIRenderer& ui, const MeteorRect& r, float fmx, float fmy) {
        static constexpr const char* ICON_CLOSE[11] = {
            "##.......##", "###.....###", ".###...###.", "..###.###..", "...#####...",
            "....###....", "...#####...", "..###.###..", ".###...###.", "###.....###", "##.......##",
        };
        bool hov = r.hit(fmx, fmy);
        float t = 2.0f;
        ui.draw_rect(r.x - t, r.y - t, r.w + 2.0f * t, r.h + 2.0f * t, 0.0f, 0.0f, 0.0f, 0.55f);
        ui.draw_rect(r.x, r.y, r.w, r.h, hov ? 0.62f : 0.14f, hov ? 0.16f : 0.14f, hov ? 0.18f : 0.18f, hov ? 0.90f : 0.72f);
        ui.draw_rect(r.x, r.y, r.w, t, 1.0f, 1.0f, 1.0f, hov ? 0.55f : 0.28f);
        ui.draw_rect(r.x, r.y, t, r.h, 1.0f, 1.0f, 1.0f, hov ? 0.55f : 0.28f);
        ui.draw_rect(r.x, r.y + r.h - t, r.w, t, 0.0f, 0.0f, 0.0f, 0.42f);
        ui.draw_rect(r.x + r.w - t, r.y, t, r.h, 0.0f, 0.0f, 0.0f, 0.42f);
        float px = std::max(1.0f, std::floor(std::min(r.w, r.h) * 0.52f / 11.0f));
        float ox = std::floor(r.x + (r.w - 11.0f * px) * 0.5f);
        float oy = std::floor(r.y + (r.h - 11.0f * px) * 0.5f);
        for (int pass = 0; pass < 2; pass++) {
            float dx = (pass == 0) ? px : 0.0f;
            float dy = (pass == 0) ? px : 0.0f;
            float ca = (pass == 0) ? 0.52f : 0.98f;
            float cr = (pass == 0) ? 0.0f : 1.0f;
            for (int y = 0; y < 11; y++) {
                int x = 0;
                while (x < 11) {
                    if (ICON_CLOSE[y][x] != '#') { x++; continue; }
                    int st = x;
                    while (x < 11 && ICON_CLOSE[y][x] == '#') x++;
                    ui.draw_rect(ox + st * px + dx, oy + y * px + dy, (x - st) * px, px, cr, cr, cr, ca);
                }
            }
        }
    }

    // ---- Draw ClickGUI: PC = classic 7-col Tab 1 + new Tab 2 (no ×); Touch = big-card Tab 1 + Tab 2 (with ×) ----
    void draw_clickgui(UIRenderer& ui, int win_w, int win_h, int mx, int my,
                       const BaritonePathfinder& bar, const FreecamState& fc, bool touch_mode = false) {
        layout_columns(win_w, win_h, false);
        float ar, ag, ab;
        accent_rgb(ar, ag, ab);
        float fmx = (float)mx, fmy = (float)my;
        float ts = calc_text_scale(win_h);
        float small_ts = (ts >= 3.0f) ? 2.0f : ts;
        float tab_ts = touch_mode ? ts : ((win_w >= 1400 || win_h >= 820) ? 2.0f : 1.75f);

        // Subtle dark tint over frosted backdrop blur
        ui.draw_rect(0.0f, 0.0f, (float)win_w, (float)win_h, 0.03f, 0.03f, 0.05f, 0.30f);

        // Top Bar: Touch has [ 功能开关 ] [ 像素 × ] [ 寻路与任务 ]; PC has [ 功能开关 ] [ 寻路与任务 ] (no ×)
        MeteorRect cl = get_close_rect(win_w, win_h);
        auto tabs = get_top_tab_rects(win_w, win_h, touch_mode);
        const char* tab_lbls[2] = { u8"功能开关", u8"寻路与任务" };
        for (int i = 0; i < 2; i++) {
            bool sel = ((int)active_tab == i);
            bool hov = tabs[i].hit(fmx, fmy);
            ui.draw_rect(tabs[i].x - 2.0f, tabs[i].y - 2.0f, tabs[i].w + 4.0f, tabs[i].h + 4.0f, 0.0f, 0.0f, 0.0f, 0.55f);
            ui.draw_rect(tabs[i].x, tabs[i].y, tabs[i].w, tabs[i].h,
                         sel ? ar * 0.80f : (hov ? 0.24f : 0.12f),
                         sel ? ag * 0.80f : (hov ? 0.25f : 0.13f),
                         sel ? ab * 0.80f : (hov ? 0.32f : 0.18f), 0.94f);
            if (sel) ui.draw_rect(tabs[i].x, tabs[i].y + tabs[i].h - 3.0f, tabs[i].w, 3.0f, ar, ag, ab, 1.0f);
            float tw = ui.text_width(tab_lbls[i], tab_ts);
            ui.draw_string(tab_lbls[i], std::floor(tabs[i].x + (tabs[i].w - tw) * 0.5f),
                           std::floor(tabs[i].y + (tabs[i].h - 8.0f * tab_ts) * 0.5f), tab_ts,
                           1.0f, 1.0f, 1.0f, 1.0f, true);
        }
        if (touch_mode) {
            draw_pixel_close(ui, cl, fmx, fmy);
        }

        float panel_top = touch_mode ? (cl.y + cl.h + 12.0f) : ((win_w >= 1400 || win_h >= 820) ? 60.0f : 52.0f);
        float panel_x = std::floor((float)win_w * 0.04f);
        float panel_w = std::floor((float)win_w - panel_x * 2.0f);
        float panel_h = std::floor((float)win_h - panel_top - 14.0f);

        if (active_tab == MeteorTab::MODULES && !touch_mode) {
            // Classic 7-column draggable desktop Meteor ClickGUI (crisp 2x integer font on fullscreen/1080p+)
            int hovered_mod_idx = -1;
            const bool big = (win_w >= 1400 || win_h >= 820);
            const float hdr_h = col_hdr_h(win_w, win_h);
            const float row_h = col_row_h(win_w, win_h);
            const float sch_h = col_search_h(win_w, win_h);
            const float c_ts = big ? 2.0f : 1.5f;
            const float c_hdr_ts = big ? 2.0f : 1.5f;
            const float tag_ts = big ? 1.5f : 1.25f;
            for (size_t ci = 0; ci < columns.size(); ci++) {
                const auto& col = columns[ci];
                auto idxs = get_col_module_indices(col);
                // Column outer shadow
                float body_h = 0.0f;
                if (!col.collapsed) {
                    body_h = (col.is_search ? sch_h + 4.0f : 0.0f) + (float)idxs.size() * row_h + 4.0f;
                }
                ui.draw_rect(col.x - 1.0f, col.y - 1.0f, col.w + 2.0f, hdr_h + body_h + 2.0f, 0.0f, 0.0f, 0.0f, 0.58f);
                // Header
                ui.draw_rect(col.x, col.y, col.w, hdr_h, ar * 0.78f, ag * 0.78f, ab * 0.78f, 0.96f);
                ui.draw_rect(col.x, col.y + hdr_h - 2.0f, col.w, 2.0f, ar, ag, ab, 1.0f);
                ui.draw_string(col.zh_title, col.x + 8.0f, std::floor(col.y + (hdr_h - 8.0f * c_hdr_ts) * 0.5f),
                               c_hdr_ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
                const char* sign = col.collapsed ? "+" : "-";
                float sw = ui.text_width(sign, c_hdr_ts);
                ui.draw_string(sign, col.x + col.w - sw - 8.0f, std::floor(col.y + (hdr_h - 8.0f * c_hdr_ts) * 0.5f),
                               c_hdr_ts, 0.95f, 0.95f, 1.0f, 0.95f, true);

                if (col.collapsed) continue;
                float ry = col.y + hdr_h;
                ui.draw_rect(col.x, ry, col.w, body_h, 0.06f, 0.07f, 0.10f, 0.91f);
                if (col.is_search) {
                    MeteorRect sb = { col.x + 4.0f, ry + 3.0f, col.w - 8.0f, sch_h - 4.0f };
                    ui.draw_rect(sb.x - 1.0f, sb.y - 1.0f, sb.w + 2.0f, sb.h + 2.0f,
                                 search_focused ? ar : 0.28f, search_focused ? ag : 0.30f, search_focused ? ab : 0.38f, 0.95f);
                    ui.draw_rect(sb.x, sb.y, sb.w, sb.h, 0.03f, 0.04f, 0.06f, 0.96f);
                    std::string st = search_text.empty() ? (search_focused ? "|" : u8"搜索...") : (search_text + (search_focused ? "|" : ""));
                    float st_ts = big ? 2.0f : 1.5f;
                    ui.draw_string(st, sb.x + 6.0f, std::floor(sb.y + (sb.h - 8.0f * st_ts) * 0.5f), st_ts,
                                   search_text.empty() && !search_focused ? 0.55f : 0.98f,
                                   search_text.empty() && !search_focused ? 0.58f : 0.98f,
                                   search_text.empty() && !search_focused ? 0.66f : 1.0f, 1.0f, true);
                    ry += sch_h + 2.0f;
                } else {
                    ry += 2.0f;
                }
                for (int mi : idxs) {
                    const auto& m = modules[mi];
                    MeteorRect row = { col.x + 2.0f, ry, col.w - 4.0f, row_h - 1.0f };
                    bool hov = (settings_mod_idx < 0) && row.hit(fmx, fmy);
                    if (hov) hovered_mod_idx = mi;
                    ui.draw_rect(row.x, row.y, row.w, row.h,
                                 m.enabled ? (hov ? std::min(1.0f, ar * 0.58f) : ar * 0.44f) : (hov ? 0.20f : 0.10f),
                                 m.enabled ? (hov ? std::min(1.0f, ag * 0.58f) : ag * 0.44f) : (hov ? 0.21f : 0.11f),
                                 m.enabled ? (hov ? std::min(1.0f, ab * 0.58f) : ab * 0.44f) : (hov ? 0.27f : 0.15f), 0.94f);
                    if (m.enabled) ui.draw_rect(row.x, row.y, 3.0f, row.h, ar, ag, ab, 1.0f);
                    ui.draw_string(m.zh_name, row.x + 8.0f, std::floor(row.y + (row.h - 8.0f * c_ts) * 0.5f),
                                   c_ts, m.enabled ? 1.0f : 0.88f, m.enabled ? 1.0f : 0.90f, m.enabled ? 1.0f : 0.95f, 1.0f, true);
                    std::string tag = (m.keybind > 0) ? vk_name(m.keybind) : (!m.settings.empty() ? "..." : "");
                    if (!tag.empty()) {
                        float ttw = ui.text_width(tag, tag_ts);
                        ui.draw_string(tag, row.x + row.w - ttw - 6.0f, std::floor(row.y + (row.h - 8.0f * tag_ts) * 0.5f),
                                       tag_ts, 0.72f, 0.75f, 0.84f, 0.92f, true);
                    }
                    ry += row_h;
                }
            }

            // Bottom description tooltip bar for hovered module
            if (hovered_mod_idx >= 0 && settings_mod_idx < 0) {
                const auto& hm = modules[hovered_mod_idx];
                std::string tip = hm.zh_name + " (" + hm.en_name + ") — " + hm.desc + u8"   [左键开关 / 右键设置]";
                float d_ts = big ? 2.0f : 1.5f;
                float dw = ui.text_width(tip, d_ts) + 22.0f;
                float dh = big ? 34.0f : 26.0f;
                float dx = std::floor(((float)win_w - dw) * 0.5f);
                float dy = (float)win_h - dh - 10.0f;
                ui.draw_rect(dx - 1.0f, dy - 1.0f, dw + 2.0f, dh + 2.0f, ar, ag, ab, 0.90f);
                ui.draw_rect(dx, dy, dw, dh, 0.05f, 0.06f, 0.09f, 0.92f);
                ui.draw_string(tip, dx + 11.0f, std::floor(dy + (dh - 8.0f * d_ts) * 0.5f), d_ts, 0.95f, 0.96f, 1.0f, 1.0f, true);
            }

            if (settings_mod_idx >= 0 && settings_mod_idx < (int)modules.size()) {
                draw_settings_modal(ui, win_w, win_h, fmx, fmy, ar, ag, ab, bar);
            }
        } else if (active_tab == MeteorTab::MODULES) {
            ui.draw_rect(panel_x - 2.0f, panel_top - 2.0f, panel_w + 4.0f, panel_h + 4.0f, 0.0f, 0.0f, 0.0f, 0.45f);
            ui.draw_rect(panel_x, panel_top, panel_w, panel_h, 0.06f, 0.07f, 0.10f, 0.86f);

            // Search bar
            float pad = 12.0f;
            float sh = std::clamp(panel_h * 0.085f, 34.0f, 44.0f);
            MeteorRect sbox = { panel_x + pad, panel_top + pad, panel_w - pad * 2.0f, sh };
            ui.draw_rect(sbox.x - 1.0f, sbox.y - 1.0f, sbox.w + 2.0f, sbox.h + 2.0f,
                         search_focused ? ar : 0.28f, search_focused ? ag : 0.30f, search_focused ? ab : 0.38f, 0.95f);
            ui.draw_rect(sbox.x, sbox.y, sbox.w, sbox.h, 0.03f, 0.04f, 0.06f, 0.95f);
            std::string stxt = search_text.empty()
                ? (search_focused ? "|" : u8"搜索功能 (支持中/英文)...")
                : (search_text + (search_focused ? "|" : ""));
            ui.draw_string(stxt, sbox.x + 12.0f, std::floor(sbox.y + (sbox.h - 8.0f * small_ts) * 0.5f), small_ts,
                           search_text.empty() && !search_focused ? 0.58f : 0.98f,
                           search_text.empty() && !search_focused ? 0.62f : 0.98f,
                           search_text.empty() && !search_focused ? 0.70f : 1.0f, 1.0f, true);

            // Responsive large card grid (3 cols on compact/mobile, 4 cols on wide)
            std::vector<int> shown;
            for (size_t i = 0; i < modules.size(); i++) {
                if (search_text.empty() || matches_search(modules[i], search_text)) shown.push_back((int)i);
            }
            int cols = (panel_w >= 1100.0f) ? 4 : 3;
            float gap = 10.0f;
            float grid_y = sbox.y + sbox.h + 12.0f;
            float grid_h = panel_top + panel_h - grid_y - pad;
            float card_w = std::floor((panel_w - pad * 2.0f - gap * (cols - 1)) / (float)cols);
            float card_h = std::clamp(grid_h / 6.2f, 44.0f, 58.0f);

            int total_rows = ((int)shown.size() + cols - 1) / cols;
            float max_scroll = std::max(0.0f, (float)total_rows * (card_h + gap) - grid_h);
            modules_scroll = std::clamp(modules_scroll, 0.0f, max_scroll);

            for (size_t k = 0; k < shown.size(); k++) {
                int r_i = (int)k / cols;
                int c_i = (int)k % cols;
                float cy = grid_y + (float)r_i * (card_h + gap) - modules_scroll;
                if (cy < grid_y - 2.0f || cy + card_h > grid_y + grid_h + 2.0f) continue;
                float cx = panel_x + pad + (float)c_i * (card_w + gap);
                const auto& m = modules[shown[k]];
                MeteorRect card = { cx, cy, card_w, card_h };
                bool hov = (settings_mod_idx < 0) && card.hit(fmx, fmy);

                ui.draw_rect(cx, cy, card_w, card_h,
                             m.enabled ? (hov ? std::min(1.0f, ar * 0.56f) : ar * 0.42f) : (hov ? 0.20f : 0.12f),
                             m.enabled ? (hov ? std::min(1.0f, ag * 0.56f) : ag * 0.42f) : (hov ? 0.21f : 0.13f),
                             m.enabled ? (hov ? std::min(1.0f, ab * 0.56f) : ab * 0.42f) : (hov ? 0.27f : 0.18f), 0.94f);
                if (m.enabled) ui.draw_rect(cx, cy, 4.0f, card_h, ar, ag, ab, 1.0f);

                ui.draw_string(m.zh_name, cx + 12.0f, std::floor(cy + (card_h - 8.0f * ts) * 0.5f), ts,
                               m.enabled ? 1.0f : 0.88f, m.enabled ? 1.0f : 0.90f, m.enabled ? 1.0f : 0.95f, 1.0f, true);

                // Gear / Settings button on right side of card (works via single tap on touch!)
                if (!m.settings.empty()) {
                    float gw = std::clamp(card_h * 0.85f, 36.0f, 48.0f);
                    MeteorRect gear = { cx + card_w - gw, cy, gw, card_h };
                    bool gh = (settings_mod_idx < 0) && gear.hit(fmx, fmy);
                    ui.draw_rect(gear.x, gear.y + 4.0f, 1.0f, gear.h - 8.0f, 1.0f, 1.0f, 1.0f, 0.16f);
                    if (gh) ui.draw_rect(gear.x, gear.y, gear.w, gear.h, 1.0f, 1.0f, 1.0f, 0.12f);
                    float dw = ui.text_width("...", small_ts);
                    ui.draw_string("...", std::floor(gear.x + (gear.w - dw) * 0.5f),
                                   std::floor(gear.y + (gear.h - 8.0f * small_ts) * 0.5f), small_ts,
                                   0.85f, 0.88f, 0.95f, 0.95f, true);
                }
            }

            if (settings_mod_idx >= 0 && settings_mod_idx < (int)modules.size()) {
                draw_settings_modal(ui, win_w, win_h, fmx, fmy, ar, ag, ab, bar);
            }
        } else {
            draw_pathing_tab(ui, win_w, win_h, panel_x, panel_top, panel_w, panel_h, fmx, fmy, ts, small_ts, ar, ag, ab, bar, fc);
        }
    }

    MeteorRect get_settings_modal_rect(const MeteorModule& m) const {
        float w = 390.0f;
        float base_h = 132.0f + (float)m.settings.size() * 32.0f;
        if (m.id == "baritone") base_h += 88.0f;
        float h = std::min(520.0f, base_h);
        return { set_win_x, set_win_y, w, h };
    }

    void draw_settings_modal(UIRenderer& ui, int win_w, int win_h, float fmx, float fmy,
                             float ar, float ag, float ab, const BaritonePathfinder& bar) const {
        const auto& m = modules[settings_mod_idx];
        MeteorRect R = get_settings_modal_rect(m);

        // Backdrop shadow & border
        ui.draw_rect(R.x - 2.0f, R.y - 2.0f, R.w + 4.0f, R.h + 4.0f, ar, ag, ab, 0.96f);
        ui.draw_rect(R.x, R.y, R.w, R.h, 0.08f, 0.09f, 0.13f, 0.97f);

        // Header
        ui.draw_rect(R.x, R.y, R.w, 30.0f, ar * 0.85f, ag * 0.85f, ab * 0.85f, 0.98f);
        std::string title = m.zh_name + " (" + m.en_name + u8") - 模块设置";
        ui.draw_string(title, R.x + 12.0f, R.y + 8.0f, 1.6f, 1.0f, 1.0f, 1.0f, 1.0f, true);
        MeteorRect close_r = { R.x + R.w - 28.0f, R.y + 4.0f, 22.0f, 22.0f };
        ui.draw_rect(close_r.x, close_r.y, close_r.w, close_r.h, close_r.hit(fmx, fmy) ? 0.85f : 0.55f, 0.18f, 0.22f, 0.95f);
        ui.draw_string("X", close_r.x + 7.0f, close_r.y + 4.0f, 1.5f, 1.0f, 1.0f, 1.0f, 1.0f, true);

        // Description
        ui.draw_string(m.desc, R.x + 12.0f, R.y + 38.0f, 1.35f, 0.72f, 0.76f, 0.84f, 1.0f, true);

        // Top controls row: Enabled switch + Keybind button + Reset button
        float cy = R.y + 60.0f;
        MeteorRect en_r = { R.x + 12.0f, cy, 114.0f, 26.0f };
        ui.draw_rect(en_r.x, en_r.y, en_r.w, en_r.h,
                     m.enabled ? ar * 0.75f : 0.16f, m.enabled ? ag * 0.75f : 0.17f, m.enabled ? ab * 0.75f : 0.22f, 0.95f);
        std::string en_lbl = m.enabled ? u8"状态: 已开启" : u8"状态: 已关闭";
        ui.draw_string(en_lbl, en_r.x + 10.0f, en_r.y + 6.0f, 1.45f, 1.0f, 1.0f, 1.0f, 1.0f, true);

        MeteorRect key_r = { R.x + 134.0f, cy, 150.0f, 26.0f };
        ui.draw_rect(key_r.x, key_r.y, key_r.w, key_r.h, binding_key ? ar * 0.6f : 0.16f, binding_key ? ag * 0.6f : 0.17f, binding_key ? ab * 0.6f : 0.22f, 0.95f);
        std::string klbl = binding_key ? u8"请按任意键 (Esc清除)" : (u8"快捷键: " + vk_name(m.keybind));
        ui.draw_string(klbl, key_r.x + 8.0f, key_r.y + 6.0f, 1.45f, 0.95f, 0.95f, 1.0f, 1.0f, true);

        MeteorRect rst_r = { R.x + 292.0f, cy, 86.0f, 26.0f };
        ui.draw_rect(rst_r.x, rst_r.y, rst_r.w, rst_r.h, rst_r.hit(fmx, fmy) ? 0.28f : 0.18f, 0.19f, 0.24f, 0.95f);
        ui.draw_string(u8"恢复默认", rst_r.x + 12.0f, rst_r.y + 6.0f, 1.45f, 0.95f, 0.95f, 1.0f, 1.0f, true);

        cy += 38.0f;
        ui.draw_rect(R.x + 12.0f, cy - 4.0f, R.w - 24.0f, 1.0f, 0.24f, 0.26f, 0.34f, 0.8f);

        for (size_t si = 0; si < m.settings.size(); si++) {
            const auto& s = m.settings[si];
            MeteorRect row = { R.x + 12.0f, cy, R.w - 24.0f, 26.0f };
            if (s.type == MeteorSetType::BOOL_T) {
                ui.draw_rect(row.x, row.y, row.w, row.h, row.hit(fmx, fmy) ? 0.15f : 0.11f, row.hit(fmx, fmy) ? 0.16f : 0.12f, row.hit(fmx, fmy) ? 0.21f : 0.16f, 0.9f);
                ui.draw_string(s.label, row.x + 8.0f, row.y + 6.0f, 1.45f, 0.92f, 0.94f, 0.98f, 1.0f, true);
                MeteorRect pill = { row.x + row.w - 46.0f, row.y + 4.0f, 38.0f, 18.0f };
                ui.draw_rect(pill.x, pill.y, pill.w, pill.h, s.bval ? ar : 0.22f, s.bval ? ag : 0.23f, s.bval ? ab : 0.28f, 0.96f);
                float kx = s.bval ? (pill.x + pill.w - 15.0f) : (pill.x + 3.0f);
                ui.draw_rect(kx, pill.y + 2.0f, 12.0f, 14.0f, 1.0f, 1.0f, 1.0f, 0.98f);
            } else if (s.type == MeteorSetType::ENUM_T) {
                ui.draw_rect(row.x, row.y, row.w, row.h, row.hit(fmx, fmy) ? 0.16f : 0.11f, row.hit(fmx, fmy) ? 0.17f : 0.12f, row.hit(fmx, fmy) ? 0.23f : 0.16f, 0.9f);
                ui.draw_string(s.label, row.x + 8.0f, row.y + 6.0f, 1.45f, 0.92f, 0.94f, 0.98f, 1.0f, true);
                std::string eval = (s.ival >= 0 && s.ival < (int)s.enum_opts.size()) ? s.enum_opts[s.ival] : "?";
                float ew = ui.text_width(eval, 1.4f) + 14.0f;
                ui.draw_rect(row.x + row.w - ew - 4.0f, row.y + 3.0f, ew, 20.0f, ar * 0.55f, ag * 0.55f, ab * 0.55f, 0.95f);
                ui.draw_string(eval, row.x + row.w - ew + 3.0f, row.y + 6.0f, 1.4f, 1.0f, 1.0f, 1.0f, 1.0f, true);
            } else {
                float ratio = (s.type == MeteorSetType::FLOAT_T)
                    ? ((s.fval - s.fmin) / std::max(1e-5f, s.fmax - s.fmin))
                    : ((float)(s.ival - s.imin) / std::max(1, s.imax - s.imin));
                ratio = std::clamp(ratio, 0.0f, 1.0f);
                ui.draw_rect(row.x, row.y, row.w, row.h, 0.10f, 0.11f, 0.15f, 0.95f);
                ui.draw_rect(row.x, row.y, row.w * ratio, row.h, ar * 0.62f, ag * 0.62f, ab * 0.62f, 0.92f);
                ui.draw_rect(row.x + row.w * ratio - 2.0f, row.y, 4.0f, row.h, ar, ag, ab, 1.0f);
                char vbuf[32];
                if (s.type == MeteorSetType::FLOAT_T) snprintf(vbuf, sizeof(vbuf), "%.2f", s.fval);
                else snprintf(vbuf, sizeof(vbuf), "%d", s.ival);
                ui.draw_string(s.label, row.x + 8.0f, row.y + 6.0f, 1.45f, 0.95f, 0.96f, 1.0f, 1.0f, true);
                float vw = ui.text_width(vbuf, 1.45f);
                ui.draw_string(vbuf, row.x + row.w - vw - 8.0f, row.y + 6.0f, 1.45f, 1.0f, 1.0f, 1.0f, 1.0f, true);
            }
            cy += 32.0f;
        }

        if (m.id == "baritone") {
            draw_baritone_inline_controls(ui, R.x + 12.0f, cy + 4.0f, R.w - 24.0f, fmx, fmy, ar, ag, ab, bar);
        }
    }

    void draw_baritone_inline_controls(UIRenderer& ui, float x, float y, float w, float fmx, float fmy,
                                       float ar, float ag, float ab, const BaritonePathfinder& bar) const {
        ui.draw_rect(x, y - 4.0f, w, 1.0f, 0.25f, 0.28f, 0.36f, 0.85f);
        float gap = 8.0f;
        float iw = std::floor((w - 2.0f * gap) / 3.0f);
        const char* lbls[3] = { "X:", "Y:", "Z:" };
        const std::string* vals[3] = { &bar_x, &bar_y, &bar_z };
        for (int i = 0; i < 3; i++) {
            float bw_i = (i == 2) ? (w - 2.0f * (iw + gap)) : iw;
            MeteorRect b = { x + i * (iw + gap), y + 2.0f, bw_i, 26.0f };
            bool foc = (bar_focus == i + 1);
            ui.draw_rect(b.x - 1.0f, b.y - 1.0f, b.w + 2.0f, b.h + 2.0f, foc ? ar : 0.25f, foc ? ag : 0.27f, foc ? ab : 0.34f, 0.95f);
            ui.draw_rect(b.x, b.y, b.w, b.h, 0.05f, 0.06f, 0.08f, 0.96f);
            std::string t = std::string(lbls[i]) + *vals[i] + (foc ? "_" : "");
            ui.draw_string(t, b.x + 6.0f, b.y + 6.0f, 1.4f, 0.96f, 0.96f, 1.0f, 1.0f, true);
        }
        float by = y + 36.0f;
        const char* btns[3] = { u8"开始前往", bar.paused ? u8"继续" : u8"暂停", u8"停止" };
        for (int i = 0; i < 3; i++) {
            float bw_i = (i == 2) ? (w - 2.0f * (iw + gap)) : iw;
            MeteorRect b = { x + i * (iw + gap), by, bw_i, 28.0f };
            bool hov = b.hit(fmx, fmy);
            ui.draw_rect(b.x, b.y, b.w, b.h,
                         (i == 0 || hov) ? ar * 0.72f : 0.16f,
                         (i == 0 || hov) ? ag * 0.72f : 0.17f,
                         (i == 0 || hov) ? ab * 0.72f : 0.22f, 0.96f);
            float tw = ui.text_width(btns[i], 1.5f);
            ui.draw_string(btns[i], std::floor(b.x + (b.w - tw) * 0.5f), b.y + 7.0f, 1.5f, 1.0f, 1.0f, 1.0f, 1.0f, true);
        }
    }

    void draw_pathing_tab(UIRenderer& ui, int win_w, int win_h, float px, float py, float pw, float ph,
                          float fmx, float fmy, float ts, float small_ts,
                          float ar, float ag, float ab, const BaritonePathfinder& bar, const FreecamState& fc) const {
        float gap = 12.0f;
        float lw = std::floor((pw - gap) * 0.47f);
        float rw = pw - gap - lw;
        float pad = 12.0f;

        // Left Panel: Command runner (; chaining) + Quick chips + Pathing toggles
        ui.draw_rect(px - 2.0f, py - 2.0f, lw + 4.0f, ph + 4.0f, 0.0f, 0.0f, 0.0f, 0.45f);
        ui.draw_rect(px, py, lw, ph, 0.06f, 0.07f, 0.10f, 0.88f);

        float cy = py + pad;
        ui.draw_string(u8"选择获取物品 (点击打开物品栏):", px + pad, cy, small_ts, 0.88f, 0.92f, 1.0f, 1.0f, true);
        cy += std::floor(8.0f * small_ts + 8.0f);

        float inp_h = std::clamp(ph * 0.09f, 36.0f, 48.0f);
        MeteorRect cbox = { px + pad, cy, lw - pad * 2.0f, inp_h };
        bool cbox_hov = cbox.hit(fmx, fmy);
        bool has_pick = !picked_item_label.empty();
        ui.draw_rect(cbox.x - 1.0f, cbox.y - 1.0f, cbox.w + 2.0f, cbox.h + 2.0f,
                     (cbox_hov || has_pick) ? ar : 0.30f,
                     (cbox_hov || has_pick) ? ag : 0.32f,
                     (cbox_hov || has_pick) ? ab : 0.40f, 0.95f);
        ui.draw_rect(cbox.x, cbox.y, cbox.w, cbox.h,
                     cbox_hov ? 0.14f : 0.09f,
                     cbox_hov ? 0.16f : 0.11f,
                     cbox_hov ? 0.22f : 0.16f, 0.96f);
        std::string cdisp = has_pick
            ? (std::string(u8"已选目标: ") + picked_item_label + u8"   [点击更换]")
            : std::string(u8"点击打开物品栏选择要获取的物品...");
        ui.draw_string(cdisp, cbox.x + 10.0f, std::floor(cbox.y + (cbox.h - 8.0f * small_ts) * 0.5f), small_ts,
                       has_pick ? 1.0f : 0.82f,
                       has_pick ? 1.0f : 0.86f,
                       has_pick ? 1.0f : 0.94f, 1.0f, true);
        cy += inp_h + 8.0f;

        // Run / Pause / Stop row
        float bh = std::clamp(ph * 0.088f, 34.0f, 44.0f);
        float bw = std::floor((lw - pad * 2.0f - 16.0f) / 3.0f);
        const char* act_lbls[3] = { u8"执行命令", bar.paused ? u8"继续" : u8"暂停", u8"停止清空" };
        for (int i = 0; i < 3; i++) {
            float bwi = (i == 2) ? (lw - pad * 2.0f - 2.0f * (bw + 8.0f)) : bw;
            MeteorRect br = { px + pad + i * (bw + 8.0f), cy, bwi, bh };
            bool hov = br.hit(fmx, fmy);
            float cr = (i == 0) ? ar * 0.78f : ((i == 2) ? 0.55f : 0.18f);
            float cg = (i == 0) ? ag * 0.78f : ((i == 2) ? 0.16f : 0.20f);
            float cb = (i == 0) ? ab * 0.78f : ((i == 2) ? 0.18f : 0.26f);
            if (hov) { cr = std::min(1.0f, cr + 0.12f); cg = std::min(1.0f, cg + 0.12f); cb = std::min(1.0f, cb + 0.12f); }
            ui.draw_rect(br.x, br.y, br.w, br.h, cr, cg, cb, 0.95f);
            float tw = ui.text_width(act_lbls[i], small_ts);
            ui.draw_string(act_lbls[i], std::floor(br.x + (br.w - tw) * 0.5f),
                           std::floor(br.y + (br.h - 8.0f * small_ts) * 0.5f), small_ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
        }
        cy += bh + 10.0f;

        // Quick Action Chips (5 buttons)
        const char* q_lbls[5] = { u8"木头x16", u8"铁锭x16", u8"钻石镐", fc.active ? u8"关灵魂出窍" : u8"灵魂出窍", u8"紧急掩体" };
        float qh = std::clamp(ph * 0.082f, 32.0f, 40.0f);
        float qgap = 6.0f;
        float qw = std::floor((lw - pad * 2.0f - qgap * 4.0f) / 5.0f);
        for (int i = 0; i < 5; i++) {
            float qwi = (i == 4) ? (lw - pad * 2.0f - 4.0f * (qw + qgap)) : qw;
            MeteorRect qr = { px + pad + i * (qw + qgap), cy, qwi, qh };
            bool active_q = (i == 3 && fc.active);
            ui.draw_rect(qr.x, qr.y, qr.w, qr.h,
                         active_q ? ar * 0.72f : (qr.hit(fmx, fmy) ? 0.24f : 0.14f),
                         active_q ? ag * 0.72f : (qr.hit(fmx, fmy) ? 0.26f : 0.16f),
                         active_q ? ab * 0.72f : (qr.hit(fmx, fmy) ? 0.34f : 0.22f), 0.94f);
            float qs = (ui.text_width(q_lbls[i], 2.0f) <= qwi - 8.0f) ? 2.0f : 1.0f;
            float tw = ui.text_width(q_lbls[i], qs);
            ui.draw_string(q_lbls[i], std::floor(qr.x + (qr.w - tw) * 0.5f),
                           std::floor(qr.y + (qr.h - 8.0f * qs) * 0.5f), qs, 0.96f, 0.97f, 1.0f, 1.0f, true);
        }
        cy += qh + 12.0f;

        // 2-Column Pathing & HUD Settings Grid (10 toggles)
        float rem_h = py + ph - cy - pad;
        float tgap = 8.0f;
        float th = std::clamp((rem_h - 4.0f * tgap) / 5.0f, 32.0f, 44.0f);
        float tcw = std::floor((lw - pad * 2.0f - tgap) * 0.5f);
        float trw = lw - pad * 2.0f - tcw - tgap;
        const auto* bm = find("baritone");
        const auto* am = find("altoclef");
        struct Tog { std::string lbl; bool on; };
        Tog togs[10] = {
            { u8"允许挖掘方块", bm ? bm->get_bool("break_blocks", false) : false },
            { u8"允许搭方块",   bm ? bm->get_bool("place_blocks", false) : false },
            { u8"允许跑酷跳跃", bm ? bm->get_bool("parkour", true) : true },
            { u8"自动疾跑",     bm ? bm->get_bool("sprint", true) : true },
            { u8"平地跑跳",     bm ? bm->get_bool("sprint_jump", true) : true },
            { u8"避开危险",     bm ? bm->get_bool("avoid_hazards", true) : true },
            { u8"避怪躲箭",     bm ? bm->get_bool("avoid_mobs", true) : true },
            { u8"显示3D路径",   bm ? bm->get_bool("render_path", true) : true },
            { u8"自动筹备食物", am ? am->get_bool("auto_food", true) : true },
            { u8"顶部状态提示", show_task_hud },
        };
        for (int i = 0; i < 10; i++) {
            int col = i % 2, row = i / 2;
            MeteorRect r = { px + pad + col * (tcw + tgap), cy + row * (th + tgap), col == 0 ? tcw : trw, th };
            bool on = togs[i].on;
            ui.draw_rect(r.x, r.y, r.w, r.h, on ? ar * 0.48f : 0.13f, on ? ag * 0.48f : 0.14f, on ? ab * 0.48f : 0.19f, 0.94f);
            if (on) ui.draw_rect(r.x, r.y, 4.0f, r.h, ar, ag, ab, 1.0f);
            std::string txt = togs[i].lbl + (on ? u8": 开" : u8": 关");
            ui.draw_string(txt, r.x + 12.0f, std::floor(r.y + (r.h - 8.0f * small_ts) * 0.5f), small_ts,
                           1.0f, 1.0f, 1.0f, 1.0f, true);
        }

        // Right Panel: Graphical Chinese Task Tree & Dynamic Budget Canvas
        float rx = px + lw + gap;
        ui.draw_rect(rx - 2.0f, py - 2.0f, rw + 4.0f, ph + 4.0f, 0.0f, 0.0f, 0.0f, 0.45f);
        ui.draw_rect(rx, py, rw, ph, 0.055f, 0.065f, 0.095f, 0.90f);

        TaskTreeSnapshot snap = on_get_task_snapshot ? on_get_task_snapshot() : TaskTreeSnapshot{};
        float crisp_big = (small_ts >= 1.8f) ? 2.0f : std::max(1.0f, std::round(small_ts));
        float crisp_sub = (rw >= 580.0f && ph >= 480.0f) ? crisp_big : 1.0f;
        float hdr_h = (crisp_big >= 2.0f) ? 44.0f : 36.0f;
        ui.draw_rect(rx, py, rw, hdr_h, ar * 0.72f, ag * 0.72f, ab * 0.72f, 0.96f);
        std::string hdr_title = snap.active && !snap.root_title_zh.empty()
            ? (std::string(u8"任务树 · ") + snap.root_title_zh)
            : std::string(u8"任务树与预计耗时");
        float hts = crisp_big;
        ui.draw_string(hdr_title, rx + 12.0f, std::floor(py + (hdr_h - 8.0f * hts) * 0.5f), hts, 1.0f, 1.0f, 1.0f, 1.0f, true);

        // Right-aligned total ETA pill in header
        std::string total_eta_txt = snap.active
            ? (std::string(u8"总预计 ") + format_eta_zh(snap.total_eta_sec))
            : std::string(u8"空闲");
        float eta_ts = (ui.text_width(hdr_title, hts) + ui.text_width(total_eta_txt, crisp_big) + 56.0f <= rw) ? crisp_big : 1.0f;
        float ew = ui.text_width(total_eta_txt, eta_ts) + 16.0f;
        float eh = hdr_h - 12.0f;
        float ex = rx + rw - ew - 10.0f;
        float ey = py + 6.0f;
        ui.draw_rect(ex, ey, ew, eh, snap.active ? 0.09f : 0.12f, snap.active ? 0.11f : 0.14f, snap.active ? 0.16f : 0.19f, 0.92f);
        ui.draw_rect(ex, ey, ew, 1.0f, snap.active ? 1.0f : 0.5f, snap.active ? 0.82f : 0.55f, snap.active ? 0.30f : 0.65f, 0.85f);
        ui.draw_string(total_eta_txt, ex + 8.0f, std::floor(ey + (eh - 8.0f * eta_ts) * 0.5f), eta_ts,
                       snap.active ? 1.0f : 0.78f, snap.active ? 0.86f : 0.82f, snap.active ? 0.40f : 0.90f, 1.0f, true);

        float ly0 = py + hdr_h + 6.0f;

        // Live Dynamic Auto-Calculated Budget Strip
        if (snap.active) {
            float b_ts = crisp_sub;
            float bbar_h = (b_ts >= 2.0f) ? 34.0f : 26.0f;
            ui.draw_rect(rx + 8.0f, ly0, rw - 16.0f, bbar_h, 0.09f, 0.11f, 0.16f, 0.94f);
            ui.draw_rect(rx + 8.0f, ly0, 3.0f, bbar_h, ar, ag, ab, 0.95f);
            float bx_c = rx + 16.0f;
            float by_t = std::floor(ly0 + (bbar_h - 8.0f * b_ts) * 0.5f);
            if (!snap.active_chain_zh.empty()) {
                float cw = ui.text_width(snap.active_chain_zh, b_ts) + 12.0f;
                ui.draw_rect(bx_c, ly0 + 5.0f, cw, bbar_h - 10.0f, ar * 0.45f, ag * 0.45f, ab * 0.45f, 0.95f);
                ui.draw_string(snap.active_chain_zh, bx_c + 6.0f, by_t, b_ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
                bx_c += cw + 10.0f;
            }
            if (snap.food_target > 0) {
                bool ok = snap.food_have >= snap.food_target;
                std::string fs = std::string(u8"食物 ") + std::to_string(snap.food_have) + "/" + std::to_string(snap.food_target);
                ui.draw_string(fs, bx_c, by_t, b_ts, ok ? 0.42f : 1.0f, ok ? 0.92f : 0.78f, ok ? 0.56f : 0.34f, 1.0f, true);
                bx_c += ui.text_width(fs, b_ts) + 12.0f;
            }
            if (snap.blocks_target > 0) {
                bool ok = snap.blocks_have >= snap.blocks_target;
                std::string bs = std::string(u8"方块 ") + std::to_string(snap.blocks_have) + "/" + std::to_string(snap.blocks_target);
                ui.draw_string(bs, bx_c, by_t, b_ts, ok ? 0.42f : 0.85f, ok ? 0.92f : 0.88f, ok ? 0.56f : 0.95f, 1.0f, true);
                bx_c += ui.text_width(bs, b_ts) + 12.0f;
            }
            if (snap.coal_target > 0) {
                bool ok = snap.coal_have >= snap.coal_target;
                std::string cs = std::string(u8"燃料 ") + std::to_string(snap.coal_have) + "/" + std::to_string(snap.coal_target);
                ui.draw_string(cs, bx_c, by_t, b_ts, ok ? 0.42f : 0.98f, ok ? 0.92f : 0.68f, ok ? 0.56f : 0.38f, 1.0f, true);
            }
            if (!snap.budget_note_zh.empty()) {
                float nw = ui.text_width(snap.budget_note_zh, b_ts);
                float nx = rx + rw - 16.0f - nw;
                if (nx > bx_c + 12.0f) {
                    ui.draw_string(snap.budget_note_zh, nx, by_t, b_ts, 0.65f, 0.74f, 0.88f, 0.95f, true);
                }
            }
            ly0 += bbar_h + 8.0f;
        }

        float max_ly = py + ph - 10.0f;
        float canvas_h = std::max(40.0f, max_ly - ly0);

        if (snap.nodes.empty()) {
            // Clean visual empty state card
            float ch = std::min(150.0f, canvas_h - 16.0f);
            float cx0 = rx + 14.0f, cy0 = ly0 + 10.0f, cw0 = rw - 28.0f;
            ui.draw_rect(cx0, cy0, cw0, ch, 0.085f, 0.10f, 0.145f, 0.90f);
            ui.draw_rect(cx0, cy0, 3.0f, ch, ar * 0.8f, ag * 0.8f, ab * 0.8f, 0.9f);
            float t1s = crisp_big;
            float t2s = crisp_sub;
            ui.draw_string(u8"当前暂无进行中的任务", cx0 + 16.0f, cy0 + 18.0f, t1s, 0.94f, 0.96f, 1.0f, 1.0f, true);
            ui.draw_string(u8"点击左侧物品框或快捷按钮启动任务，支持自动拆解依赖树", cx0 + 16.0f, cy0 + 48.0f, t2s, 0.70f, 0.76f, 0.86f, 1.0f, true);
            ui.draw_string(u8"示例: 聊天栏输入  #get diamond_pickaxe  或  #get oak_log 16", cx0 + 16.0f, cy0 + 74.0f, t2s, 0.56f, 0.82f, 1.0f, 1.0f, true);
            ui.draw_string(u8"长期目标将按任务耗时与血量自动计算食物 / 方块 / 燃料预算", cx0 + 16.0f, cy0 + 100.0f, t2s, 0.62f, 0.90f, 0.68f, 1.0f, true);
            return;
        }

        // Graphical Tree Layout & Connector Pass
        struct QueuedIcon { float x, y, sz; int item_id; };
        std::vector<QueuedIcon> icons;
        icons.reserve(24);

        float node_h = (crisp_sub >= 2.0f) ? 56.0f : 44.0f;
        float node_gap = 7.0f;
        float row_pitch = node_h + node_gap;
        float total_h = (float)snap.nodes.size() * row_pitch - node_gap;
        float max_ts = std::max(0.0f, total_h - canvas_h);
        tree_scroll = std::clamp(tree_scroll, 0.0f, max_ts);

        float indent_step = std::clamp(rw * 0.036f, 18.0f, 26.0f);
        float title_ts = crisp_big;
        float sub_ts = crisp_sub;

        for (size_t i = 0; i < snap.nodes.size(); i++) {
            const auto& node = snap.nodes[i];
            float ny = ly0 + (float)i * row_pitch - tree_scroll;
            if (ny + node_h < ly0 - 1.0f || ny > max_ly + 1.0f) continue;

            // Section header bar (e.g. Command Queue)
            if (node.is_section) {
                float sx = rx + 10.0f, sw = rw - 24.0f;
                float sh_h = std::min(node_h, (sub_ts >= 2.0f) ? 32.0f : 26.0f);
                float sy = ny + (node_h - sh_h) * 0.5f;
                ui.draw_rect(sx, sy, sw, sh_h, 0.10f, 0.13f, 0.19f, 0.92f);
                ui.draw_rect(sx, sy, 3.0f, sh_h, 0.40f, 0.78f, 1.0f, 1.0f);
                ui.draw_string(node.title_zh, sx + 10.0f, std::floor(sy + (sh_h - 8.0f * sub_ts) * 0.5f), sub_ts,
                               0.58f, 0.86f, 1.0f, 1.0f, true);
                continue;
            }

            int eff_d = std::min(std::max(0, node.depth), 6);
            float card_x = rx + 12.0f + (float)eff_d * indent_step;
            float right_pad = (max_ts > 0.5f) ? 20.0f : 12.0f;
            float card_w = std::max(120.0f, rx + rw - right_pad - card_x);
            float mid_y = std::floor(ny + node_h * 0.5f);

            // Orthogonal tree branch connectors
            for (int d = 0; d < eff_d; d++) {
                float tx = std::floor(rx + 12.0f + (float)d * indent_step + indent_step * 0.42f);
                bool has_trunk = ((node.branch_mask & (1u << d)) != 0);
                if (has_trunk) {
                    float y_top = std::max(ly0, ny - node_gap);
                    float y_bot = std::min(max_ly, ny + node_h);
                    if (y_bot > y_top) ui.draw_rect(tx, y_top, 2.0f, y_bot - y_top, 0.34f, 0.42f, 0.56f, 0.72f);
                }
            }
            if (eff_d > 0) {
                float tx = std::floor(rx + 12.0f + (float)(eff_d - 1) * indent_step + indent_step * 0.42f);
                float y_top = std::max(ly0, ny - node_gap);
                float y_bot = node.is_last_child ? mid_y + 1.0f : std::min(max_ly, ny + node_h);
                if (y_bot > y_top) ui.draw_rect(tx, y_top, 2.0f, y_bot - y_top, 0.42f, 0.52f, 0.68f, 0.88f);
                if (mid_y >= ly0 && mid_y <= max_ly) {
                    ui.draw_rect(tx, mid_y, std::max(2.0f, card_x - tx), 2.0f, 0.42f, 0.52f, 0.68f, 0.88f);
                    ui.draw_rect(tx - 1.0f, mid_y - 1.0f, 4.0f, 4.0f, 0.58f, 0.70f, 0.88f, 0.95f);
                }
            }

            // Clamp drawn card vertical band to canvas bounds cleanly
            float cy_draw = std::max(ly0, ny);
            float ch_draw = std::min(max_ly, ny + node_h) - cy_draw;
            if (ch_draw < 12.0f) continue;

            // Node status palette
            float sr = 0.48f, sg = 0.56f, sb = 0.70f;
            float br = 0.085f, bg = 0.10f, bb = 0.145f;
            const char* st_tag = u8"[待执行]";
            if (node.status == TaskNodeStatus::DONE) {
                sr = 0.24f; sg = 0.82f; sb = 0.46f;
                br = 0.07f; bg = 0.125f; bb = 0.095f;
                st_tag = u8"[已完成]";
            } else if (node.status == TaskNodeStatus::ACTIVE) {
                sr = 1.0f; sg = 0.78f; sb = 0.24f;
                br = 0.135f; bg = 0.12f; bb = 0.085f;
                st_tag = u8"[进行中]";
            } else if (node.status == TaskNodeStatus::BLOCKED) {
                sr = 0.94f; sg = 0.34f; sb = 0.36f;
                br = 0.145f; bg = 0.085f; bb = 0.09f;
                st_tag = u8"[受阻]";
            }

            // Card border + background + left accent bar
            ui.draw_rect(card_x - 1.0f, cy_draw - 1.0f, card_w + 2.0f, ch_draw + 2.0f, sr * 0.55f, sg * 0.55f, sb * 0.55f, 0.72f);
            ui.draw_rect(card_x, cy_draw, card_w, ch_draw, br, bg, bb, 0.95f);
            ui.draw_rect(card_x, cy_draw, 4.0f, ch_draw, sr, sg, sb, 1.0f);

            // Only render text/icons when card is mostly unclipped
            if (ny >= ly0 - 4.0f && ny + node_h <= max_ly + 4.0f) {
                float text_x = card_x + 12.0f;
                float icon_sz = node_h - 14.0f;
                if (node.item_id > 0 && on_draw_item_icon) {
                    float ix = card_x + 9.0f;
                    float iy = ny + (node_h - icon_sz) * 0.5f - 1.0f;
                    ui.draw_rect(ix - 1.0f, iy - 1.0f, icon_sz + 2.0f, icon_sz + 2.0f, 0.04f, 0.05f, 0.08f, 0.78f);
                    icons.push_back({ ix, iy, icon_sz, node.item_id });
                    text_x = ix + icon_sz + 9.0f;
                } else {
                    float dot = 8.0f;
                    ui.draw_rect(card_x + 11.0f, mid_y - dot * 0.5f, dot, dot, sr, sg, sb, 0.96f);
                    text_x = card_x + 26.0f;
                }

                // Right-aligned per-step ETA badge
                std::string eta_lbl = (node.status == TaskNodeStatus::DONE)
                    ? std::string(u8"已完成")
                    : format_eta_zh(node.eta_sec);
                float ebw = ui.text_width(eta_lbl, sub_ts) + 12.0f;
                float ebh = 8.0f * sub_ts + 7.0f;
                float ebx = card_x + card_w - ebw - 8.0f;
                float eby = ny + 6.0f;
                ui.draw_rect(ebx, eby, ebw, ebh, sr * 0.24f, sg * 0.24f, sb * 0.24f, 0.92f);
                ui.draw_string(eta_lbl, ebx + 6.0f, std::floor(eby + (ebh - 8.0f * sub_ts) * 0.5f), sub_ts,
                               node.status == TaskNodeStatus::DONE ? 0.45f : (node.status == TaskNodeStatus::ACTIVE ? 1.0f : 0.80f),
                               node.status == TaskNodeStatus::DONE ? 0.96f : (node.status == TaskNodeStatus::ACTIVE ? 0.86f : 0.86f),
                               node.status == TaskNodeStatus::DONE ? 0.58f : (node.status == TaskNodeStatus::ACTIVE ? 0.40f : 0.94f),
                               1.0f, true);

                // Top text row: Chinese item title
                float top_y = std::floor(ny + (node_h * 0.5f - 8.0f * title_ts) * 0.5f + 1.0f);
                float max_title_w = std::max(40.0f, ebx - text_x - 8.0f);
                std::string disp_title = node.title_zh;
                float t_sc = title_ts;
                float tw_full = ui.text_width(disp_title, t_sc);
                if (tw_full > max_title_w && tw_full > 1.0f) {
                    t_sc = (t_sc >= 2.0f) ? 1.0f : t_sc;
                }
                ui.draw_string(disp_title, text_x, top_y, t_sc,
                               node.status == TaskNodeStatus::DONE ? 0.78f : 0.98f,
                               node.status == TaskNodeStatus::DONE ? 0.96f : 0.98f,
                               node.status == TaskNodeStatus::DONE ? 0.84f : 1.0f, 1.0f, true);

                // Bottom text row: [status] action + progress
                std::string sub_line = std::string(st_tag);
                if (!node.action_zh.empty()) sub_line += std::string("  ") + node.action_zh;
                if (!node.progress_zh.empty()) sub_line += std::string("  (") + node.progress_zh + ")";
                float bot_y = std::floor(ny + node_h - 8.0f * sub_ts - 8.0f);
                float s_sc = (ui.text_width(sub_line, sub_ts) > card_w - (text_x - card_x) - 10.0f && sub_ts >= 2.0f) ? 1.0f : sub_ts;
                ui.draw_string(sub_line, text_x, bot_y, s_sc,
                               node.status == TaskNodeStatus::ACTIVE ? 0.98f : 0.70f,
                               node.status == TaskNodeStatus::ACTIVE ? 0.88f : 0.76f,
                               node.status == TaskNodeStatus::ACTIVE ? 0.68f : 0.85f, 1.0f, true);
            }

            // Bottom 3px progress bar
            if (node.progress > 0.001f && ny + node_h <= max_ly + 2.0f) {
                float p_w = std::floor(card_w * std::clamp(node.progress, 0.0f, 1.0f));
                ui.draw_rect(card_x, ny + node_h - 3.0f, card_w, 3.0f, 0.02f, 0.03f, 0.05f, 0.55f);
                ui.draw_rect(card_x, ny + node_h - 3.0f, p_w, 3.0f, sr, sg, sb, 0.96f);
            }
        }

        // Scrollbar thumb
        if (max_ts > 0.5f) {
            float sb_x = rx + rw - 11.0f;
            float sb_w = 5.0f;
            ui.draw_rect(sb_x, ly0, sb_w, canvas_h, 0.14f, 0.16f, 0.22f, 0.65f);
            float thumb_h = std::max(24.0f, canvas_h * (canvas_h / std::max(canvas_h, total_h)));
            float thumb_y = ly0 + (canvas_h - thumb_h) * (tree_scroll / max_ts);
            ui.draw_rect(sb_x, thumb_y, sb_w, thumb_h, ar, ag, ab, 0.90f);
        }

        // Pass 2: flush UI rectangles/text, then overlay Minecraft item icons on visible cards
        if (!icons.empty() && on_draw_item_icon) {
            ui.flush(win_w, win_h);
            for (const auto& ic : icons) {
                on_draw_item_icon(ic.x, ic.y, ic.sz, ic.item_id);
            }
        }
    }

    // ---- Input Handlers ----
    void submit_command_form() {
        if (!cmd_text.empty() && on_run_command) {
            on_run_command(cmd_text);
        }
    }

    void submit_baritone_form() {
        auto trim = [](std::string s) {
            while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
            while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
            return s;
        };
        try {
            int gx = std::stoi(trim(bar_x));
            int gz = std::stoi(trim(bar_z));
            std::string sy = trim(bar_y);
            if (sy.empty()) {
                if (on_baritone_goto) on_baritone_goto(gx, 64, gz, false);
            } else {
                if (on_baritone_goto) on_baritone_goto(gx, std::stoi(sy), gz, true);
            }
        } catch (...) {
            if (on_chat_feedback) on_chat_feedback(u8"[Baritone] 请输入有效的整数坐标 X / Y / Z");
        }
    }

    bool handle_lmb_down(int mx, int my, int win_w, int win_h, FreecamState& fc, bool touch_mode = false) {
        if (!gui_open) return false;
        float fmx = (float)mx, fmy = (float)my;

        // Top-center pixel '×' close (touch mode only; PC has no close button)
        if (touch_mode && get_close_rect(win_w, win_h).hit(fmx, fmy)) {
            gui_open = false;
            settings_mod_idx = -1;
            search_focused = false;
            cmd_focused = false;
            bar_focus = 0;
            binding_key = false;
            return true;
        }

        // Top 2 tabs
        auto tabs = get_top_tab_rects(win_w, win_h, touch_mode);
        for (int i = 0; i < 2; i++) {
            if (tabs[i].hit(fmx, fmy)) {
                active_tab = (MeteorTab)i;
                binding_key = false;
                search_focused = false;
                cmd_focused = false;
                bar_focus = 0;
                settings_mod_idx = -1;
                return true;
            }
        }

        MeteorRect cl = get_close_rect(win_w, win_h);
        float panel_top = touch_mode ? (cl.y + cl.h + 12.0f) : 52.0f;
        float panel_x = std::floor((float)win_w * 0.04f);
        float panel_w = std::floor((float)win_w - panel_x * 2.0f);
        float panel_h = std::floor((float)win_h - panel_top - 14.0f);
        float pad = 12.0f;

        if (active_tab == MeteorTab::MODULES) {
            if (settings_mod_idx >= 0 && settings_mod_idx < (int)modules.size()) {
                auto& m = modules[settings_mod_idx];
                MeteorRect R = get_settings_modal_rect(m);
                if (!R.hit(fmx, fmy)) {
                    settings_mod_idx = -1; binding_key = false; bar_focus = 0; return true;
                }
                MeteorRect hdr = { R.x, R.y, R.w - 30.0f, 30.0f };
                MeteorRect close_r = { R.x + R.w - 28.0f, R.y + 4.0f, 22.0f, 22.0f };
                if (close_r.hit(fmx, fmy)) { settings_mod_idx = -1; binding_key = false; bar_focus = 0; return true; }
                if (hdr.hit(fmx, fmy)) {
                    dragging_set_win = true; drag_off_x = fmx - set_win_x; drag_off_y = fmy - set_win_y; return true;
                }
                float cy = R.y + 60.0f;
                MeteorRect en_r = { R.x + 12.0f, cy, 114.0f, 26.0f };
                MeteorRect key_r = { R.x + 134.0f, cy, 150.0f, 26.0f };
                MeteorRect rst_r = { R.x + 292.0f, cy, 86.0f, 26.0f };
                if (en_r.hit(fmx, fmy)) { toggle_module(m); return true; }
                if (key_r.hit(fmx, fmy)) { binding_key = !binding_key; return true; }
                if (rst_r.hit(fmx, fmy)) { m.reset_defaults(); if (on_module_toggled) on_module_toggled(m); save_config(); return true; }
                cy += 38.0f; bar_focus = 0;
                for (size_t si = 0; si < m.settings.size(); si++) {
                    auto& s = m.settings[si];
                    MeteorRect row = { R.x + 12.0f, cy, R.w - 24.0f, 26.0f };
                    if (row.hit(fmx, fmy)) {
                        if (s.type == MeteorSetType::BOOL_T) {
                            s.bval = !s.bval; if (on_module_toggled) on_module_toggled(m); save_config();
                        } else if (s.type == MeteorSetType::ENUM_T && !s.enum_opts.empty()) {
                            s.ival = (s.ival + 1) % (int)s.enum_opts.size(); if (on_module_toggled) on_module_toggled(m); save_config();
                        } else {
                            dragging_slider_idx = (int)si; update_setting_slider(m, s, fmx, row);
                        }
                        return true;
                    }
                    cy += 32.0f;
                }
                if (m.id == "baritone") {
                    handle_baritone_inline_click(R.x + 12.0f, cy + 4.0f, R.w - 24.0f, fmx, fmy);
                }
                return true;
            }

            if (!touch_mode) {
                // Classic 7-column desktop ClickGUI clicks & header drag
                search_focused = false;
                const float hdr_h = col_hdr_h(win_w, win_h);
                const float row_h = col_row_h(win_w, win_h);
                const float sch_h = col_search_h(win_w, win_h);
                for (int ci = (int)columns.size() - 1; ci >= 0; ci--) {
                    auto& col = columns[ci];
                    MeteorRect hdr = { col.x, col.y, col.w, hdr_h };
                    if (hdr.hit(fmx, fmy)) {
                        if (fmx >= col.x + col.w - 28.0f) {
                            col.collapsed = !col.collapsed;
                        } else {
                            dragging_col_idx = ci;
                            drag_off_x = fmx - col.x;
                            drag_off_y = fmy - col.y;
                        }
                        return true;
                    }
                    if (col.collapsed) continue;
                    float ry = col.y + hdr_h;
                    if (col.is_search) {
                        MeteorRect sb = { col.x + 4.0f, ry + 3.0f, col.w - 8.0f, sch_h - 4.0f };
                        if (sb.hit(fmx, fmy)) {
                            search_focused = true;
                            return true;
                        }
                        ry += sch_h + 2.0f;
                    } else {
                        ry += 2.0f;
                    }
                    auto idxs = get_col_module_indices(col);
                    for (int mi : idxs) {
                        MeteorRect row = { col.x + 2.0f, ry, col.w - 4.0f, row_h - 1.0f };
                        if (row.hit(fmx, fmy)) {
                            toggle_module(modules[mi]);
                            return true;
                        }
                        ry += row_h;
                    }
                }
                return true;
            }

            float sh = std::clamp(panel_h * 0.085f, 34.0f, 44.0f);
            MeteorRect sbox = { panel_x + pad, panel_top + pad, panel_w - pad * 2.0f, sh };
            search_focused = false;
            if (sbox.hit(fmx, fmy)) { search_focused = true; return true; }

            std::vector<int> shown;
            for (size_t i = 0; i < modules.size(); i++) {
                if (search_text.empty() || matches_search(modules[i], search_text)) shown.push_back((int)i);
            }
            int cols = (panel_w >= 1100.0f) ? 4 : 3;
            float gap = 10.0f;
            float grid_y = sbox.y + sbox.h + 12.0f;
            float grid_h = panel_top + panel_h - grid_y - pad;
            float card_w = std::floor((panel_w - pad * 2.0f - gap * (cols - 1)) / (float)cols);
            float card_h = std::clamp(grid_h / 6.2f, 44.0f, 58.0f);
            for (size_t k = 0; k < shown.size(); k++) {
                int r_i = (int)k / cols, c_i = (int)k % cols;
                float cy = grid_y + (float)r_i * (card_h + gap) - modules_scroll;
                if (cy < grid_y - 2.0f || cy + card_h > grid_y + grid_h + 2.0f) continue;
                float cx = panel_x + pad + (float)c_i * (card_w + gap);
                MeteorRect card = { cx, cy, card_w, card_h };
                if (!card.hit(fmx, fmy)) continue;
                auto& m = modules[shown[k]];
                if (!m.settings.empty()) {
                    float gw = std::clamp(card_h * 0.85f, 36.0f, 48.0f);
                    MeteorRect gear = { cx + card_w - gw, cy, gw, card_h };
                    if (gear.hit(fmx, fmy)) {
                        settings_mod_idx = shown[k];
                        binding_key = false;
                        dragging_slider_idx = -1;
                        MeteorRect R = get_settings_modal_rect(m);
                        set_win_x = std::floor(((float)win_w - R.w) * 0.5f);
                        set_win_y = std::floor(((float)win_h - R.h) * 0.5f);
                        set_win_pos_inited = true;
                        return true;
                    }
                }
                toggle_module(m);
                return true;
            }
        } else {
            // Tab 2: PATHING
            float gap = 12.0f;
            float lw = std::floor((panel_w - gap) * 0.47f);
            float ts_hit = calc_text_scale(win_h);
            float small_hit = (ts_hit >= 3.0f) ? 2.0f : ts_hit;
            float cy = panel_top + pad + std::floor(8.0f * small_hit + 8.0f);
            float inp_h = std::clamp(panel_h * 0.09f, 36.0f, 48.0f);
            MeteorRect cbox = { panel_x + pad, cy, lw - pad * 2.0f, inp_h };
            cmd_focused = false;
            if (cbox.hit(fmx, fmy)) {
                if (on_open_item_picker) on_open_item_picker();
                return true;
            }
            cy += inp_h + 8.0f;

            float bh = std::clamp(panel_h * 0.088f, 34.0f, 44.0f);
            float bw = std::floor((lw - pad * 2.0f - 16.0f) / 3.0f);
            for (int i = 0; i < 3; i++) {
                float bwi = (i == 2) ? (lw - pad * 2.0f - 2.0f * (bw + 8.0f)) : bw;
                MeteorRect br = { panel_x + pad + i * (bw + 8.0f), cy, bwi, bh };
                if (br.hit(fmx, fmy)) {
                    if (i == 0) submit_command_form();
                    else if (i == 1 && on_baritone_pause) on_baritone_pause();
                    else if (i == 2 && on_baritone_stop) on_baritone_stop();
                    return true;
                }
            }
            cy += bh + 10.0f;

            float qh = std::clamp(panel_h * 0.082f, 32.0f, 40.0f);
            float qgap = 6.0f;
            float qw = std::floor((lw - pad * 2.0f - qgap * 4.0f) / 5.0f);
            for (int i = 0; i < 5; i++) {
                float qwi = (i == 4) ? (lw - pad * 2.0f - 4.0f * (qw + qgap)) : qw;
                MeteorRect qr = { panel_x + pad + i * (qw + qgap), cy, qwi, qh };
                if (qr.hit(fmx, fmy)) {
                    if (i == 0 && on_run_command) { cmd_text = "get oak_log 16"; on_run_command(cmd_text); }
                    else if (i == 1 && on_run_command) { cmd_text = "get iron_ingot 16"; on_run_command(cmd_text); }
                    else if (i == 2 && on_run_command) { cmd_text = "get diamond_pickaxe"; on_run_command(cmd_text); }
                    else if (i == 3) { if (auto* fm = find("freecam")) toggle_module(*fm); }
                    else if (i == 4 && on_trigger_shelter) on_trigger_shelter();
                    return true;
                }
            }
            cy += qh + 12.0f;

            float rem_h = panel_top + panel_h - cy - pad;
            float tgap = 8.0f;
            float th = std::clamp((rem_h - 4.0f * tgap) / 5.0f, 32.0f, 44.0f);
            float tcw = std::floor((lw - pad * 2.0f - tgap) * 0.5f);
            float trw = lw - pad * 2.0f - tcw - tgap;
            const char* bkeys[8] = { "break_blocks", "place_blocks", "parkour", "sprint", "sprint_jump", "avoid_hazards", "avoid_mobs", "render_path" };
            for (int i = 0; i < 10; i++) {
                int col = i % 2, row = i / 2;
                MeteorRect r = { panel_x + pad + col * (tcw + tgap), cy + row * (th + tgap), col == 0 ? tcw : trw, th };
                if (r.hit(fmx, fmy)) {
                    if (i < 8) {
                        if (auto* bm = find("baritone")) {
                            bm->set_bool(bkeys[i], !bm->get_bool(bkeys[i], false));
                            if (on_module_toggled) on_module_toggled(*bm);
                            save_config();
                        }
                    } else if (i == 8) {
                        if (auto* am = find("altoclef")) {
                            am->set_bool("auto_food", !am->get_bool("auto_food", true));
                            if (on_module_toggled) on_module_toggled(*am);
                            save_config();
                        }
                    } else {
                        show_task_hud = !show_task_hud;
                        save_config();
                    }
                    return true;
                }
            }
        }
        return true;
    }

    bool handle_baritone_inline_click(float x, float y, float w, float fmx, float fmy) {
        float gap = 8.0f;
        float iw = std::floor((w - 2.0f * gap) / 3.0f);
        for (int i = 0; i < 3; i++) {
            float bw_i = (i == 2) ? (w - 2.0f * (iw + gap)) : iw;
            MeteorRect b = { x + i * (iw + gap), y + 2.0f, bw_i, 26.0f };
            if (b.hit(fmx, fmy)) { bar_focus = i + 1; return true; }
        }
        float by = y + 36.0f;
        for (int i = 0; i < 3; i++) {
            float bw_i = (i == 2) ? (w - 2.0f * (iw + gap)) : iw;
            MeteorRect b = { x + i * (iw + gap), by, bw_i, 28.0f };
            if (b.hit(fmx, fmy)) {
                if (i == 0) submit_baritone_form();
                else if (i == 1 && on_baritone_pause) on_baritone_pause();
                else if (i == 2 && on_baritone_stop) on_baritone_stop();
                return true;
            }
        }
        return false;
    }

    bool handle_rmb_down(int mx, int my, int win_w, int win_h, bool touch_mode = false) {
        if (!gui_open || active_tab != MeteorTab::MODULES) return false;
        float fmx = (float)mx, fmy = (float)my;
        if (!touch_mode) {
            const float hdr_h = col_hdr_h(win_w, win_h);
            const float row_h = col_row_h(win_w, win_h);
            const float sch_h = col_search_h(win_w, win_h);
            for (int ci = (int)columns.size() - 1; ci >= 0; ci--) {
                auto& col = columns[ci];
                MeteorRect hdr = { col.x, col.y, col.w, hdr_h };
                if (hdr.hit(fmx, fmy)) {
                    col.collapsed = !col.collapsed;
                    return true;
                }
                if (col.collapsed) continue;
                float ry = col.y + hdr_h + (col.is_search ? (sch_h + 2.0f) : 2.0f);
                auto idxs = get_col_module_indices(col);
                for (int mi : idxs) {
                    MeteorRect row = { col.x + 2.0f, ry, col.w - 4.0f, row_h - 1.0f };
                    if (row.hit(fmx, fmy)) {
                        settings_mod_idx = mi;
                        binding_key = false;
                        dragging_slider_idx = -1;
                        bar_focus = 0;
                        const auto& m = modules[mi];
                        MeteorRect R = get_settings_modal_rect(m);
                        set_win_x = std::clamp(std::floor(fmx + 12.0f), 12.0f, std::max(12.0f, (float)win_w - R.w - 12.0f));
                        set_win_y = std::clamp(std::floor(fmy - 20.0f), 48.0f, std::max(48.0f, (float)win_h - R.h - 12.0f));
                        set_win_pos_inited = true;
                        return true;
                    }
                    ry += row_h;
                }
            }
            return true;
        }
        MeteorRect cl = get_close_rect(win_w, win_h);
        float panel_top = cl.y + cl.h + 12.0f;
        float panel_x = std::floor((float)win_w * 0.04f);
        float panel_w = std::floor((float)win_w - panel_x * 2.0f);
        float panel_h = std::floor((float)win_h - panel_top - 14.0f);
        float pad = 12.0f;
        float sh = std::clamp(panel_h * 0.085f, 34.0f, 44.0f);
        std::vector<int> shown;
        for (size_t i = 0; i < modules.size(); i++) {
            if (search_text.empty() || matches_search(modules[i], search_text)) shown.push_back((int)i);
        }
        int cols = (panel_w >= 1100.0f) ? 4 : 3;
        float gap = 10.0f;
        float grid_y = panel_top + pad + sh + 12.0f;
        float grid_h = panel_top + panel_h - grid_y - pad;
        float card_w = std::floor((panel_w - pad * 2.0f - gap * (cols - 1)) / (float)cols);
        float card_h = std::clamp(grid_h / 6.2f, 44.0f, 58.0f);
        for (size_t k = 0; k < shown.size(); k++) {
            int r_i = (int)k / cols, c_i = (int)k % cols;
            float cy = grid_y + (float)r_i * (card_h + gap) - modules_scroll;
            if (cy < grid_y - 2.0f || cy + card_h > grid_y + grid_h + 2.0f) continue;
            float cx = panel_x + pad + (float)c_i * (card_w + gap);
            MeteorRect card = { cx, cy, card_w, card_h };
            if (card.hit(fmx, fmy)) {
                settings_mod_idx = shown[k];
                binding_key = false;
                dragging_slider_idx = -1;
                bar_focus = 0;
                const auto& m = modules[settings_mod_idx];
                MeteorRect R = get_settings_modal_rect(m);
                set_win_x = std::clamp(std::floor(fmx + 12.0f), 12.0f, std::max(12.0f, (float)win_w - R.w - 12.0f));
                set_win_y = std::clamp(std::floor(fmy - 20.0f), 42.0f, std::max(42.0f, (float)win_h - R.h - 12.0f));
                set_win_pos_inited = true;
                return true;
            }
        }
        return true;
    }

    void update_setting_slider(MeteorModule& m, MeteorSetting& s, float fmx, const MeteorRect& row) {
        float ratio = std::clamp((fmx - row.x) / std::max(1.0f, row.w), 0.0f, 1.0f);
        if (s.type == MeteorSetType::FLOAT_T) {
            float raw = s.fmin + ratio * (s.fmax - s.fmin);
            s.fval = std::clamp(std::round(raw * 20.0f) / 20.0f, s.fmin, s.fmax);
        } else if (s.type == MeteorSetType::INT_T) {
            s.ival = std::clamp((int)std::lround(s.imin + ratio * (float)(s.imax - s.imin)), s.imin, s.imax);
        }
        if (on_module_toggled) on_module_toggled(m);
    }

    void handle_mouse_move(int mx, int my, bool lmb_held, int win_w, int win_h) {
        if (!gui_open) return;
        if (!lmb_held) {
            dragging_slider_idx = -1;
            dragging_col_idx = -1;
            dragging_set_win = false;
            return;
        }
        float fmx = (float)mx, fmy = (float)my;
        if (dragging_col_idx >= 0 && dragging_col_idx < (int)columns.size()) {
            cols_user_moved = true;
            columns[dragging_col_idx].x = std::clamp(fmx - drag_off_x, 4.0f, std::max(4.0f, (float)win_w - columns[dragging_col_idx].w - 4.0f));
            columns[dragging_col_idx].y = std::clamp(fmy - drag_off_y, 38.0f, std::max(38.0f, (float)win_h - 40.0f));
        } else if (dragging_set_win && settings_mod_idx >= 0 && settings_mod_idx < (int)modules.size()) {
            MeteorRect R = get_settings_modal_rect(modules[settings_mod_idx]);
            set_win_x = std::clamp(fmx - drag_off_x, 4.0f, std::max(4.0f, (float)win_w - R.w - 4.0f));
            set_win_y = std::clamp(fmy - drag_off_y, 38.0f, std::max(38.0f, (float)win_h - R.h - 4.0f));
        } else if (dragging_slider_idx >= 0 && settings_mod_idx >= 0 && settings_mod_idx < (int)modules.size()) {
            auto& m = modules[settings_mod_idx];
            if (dragging_slider_idx < (int)m.settings.size()) {
                MeteorRect R = get_settings_modal_rect(m);
                MeteorRect row = { R.x + 12.0f, R.y + 98.0f + (float)dragging_slider_idx * 32.0f, R.w - 24.0f, 26.0f };
                update_setting_slider(m, m.settings[dragging_slider_idx], fmx, row);
            }
        }
    }

    void handle_lmb_up() {
        if (dragging_slider_idx >= 0) save_config();
        dragging_slider_idx = -1;
        dragging_col_idx = -1;
        dragging_set_win = false;
    }

    // Returns true if key consumed while ClickGUI is open
    bool handle_key(int vk, bool is_rshift, bool& out_want_close) {
        out_want_close = false;
        if (!gui_open) return false;
        if (binding_key && settings_mod_idx >= 0 && settings_mod_idx < (int)modules.size()) {
            if (vk == VK_ESCAPE || vk == VK_BACK || vk == VK_DELETE) {
                modules[settings_mod_idx].keybind = 0;
            } else if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU &&
                       vk != VK_LSHIFT && vk != VK_RSHIFT && vk != VK_LCONTROL && vk != VK_RCONTROL) {
                modules[settings_mod_idx].keybind = vk;
            } else {
                return true;
            }
            binding_key = false;
            save_config();
            return true;
        }
        if (vk == VK_ESCAPE) {
            if (settings_mod_idx >= 0) { settings_mod_idx = -1; return true; }
            out_want_close = true; return true;
        }
        if (is_rshift || (vk == 'B' && !search_focused && !cmd_focused && bar_focus == 0)) {
            out_want_close = true; return true;
        }
        if (cmd_focused) {
            if (cmd_cursor > cmd_text.size()) cmd_cursor = cmd_text.size();
            if (vk == VK_LEFT) { cmd_cursor = prev_utf8_off(cmd_text, cmd_cursor); return true; }
            if (vk == VK_RIGHT) { cmd_cursor = next_utf8_off(cmd_text, cmd_cursor); return true; }
            if (vk == VK_HOME) { cmd_cursor = 0; return true; }
            if (vk == VK_END) { cmd_cursor = cmd_text.size(); return true; }
            if (vk == VK_BACK) {
                if (cmd_cursor > 0) {
                    size_t p = prev_utf8_off(cmd_text, cmd_cursor);
                    cmd_text.erase(p, cmd_cursor - p);
                    cmd_cursor = p;
                }
                return true;
            }
            if (vk == VK_DELETE) {
                if (cmd_cursor < cmd_text.size()) {
                    size_t n = next_utf8_off(cmd_text, cmd_cursor);
                    cmd_text.erase(cmd_cursor, n - cmd_cursor);
                }
                return true;
            }
            if (vk == VK_RETURN) { submit_command_form(); return true; }
            return true;
        }
        if (vk == VK_BACK) {
            auto pop_one = [](std::string& s) {
                while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
                if (!s.empty()) s.pop_back();
            };
            if (bar_focus == 1) pop_one(bar_x);
            else if (bar_focus == 2) pop_one(bar_y);
            else if (bar_focus == 3) pop_one(bar_z);
            else if (search_focused) pop_one(search_text);
            return true;
        }
        if (vk == VK_TAB && (active_tab == MeteorTab::PATHING || (settings_mod_idx >= 0 && modules[settings_mod_idx].id == "baritone"))) {
            bar_focus = (bar_focus >= 1 && bar_focus < 3) ? (bar_focus + 1) : 1;
            return true;
        }
        if (vk == VK_RETURN && bar_focus > 0) {
            submit_baritone_form();
            return true;
        }
        return true;
    }

    bool handle_char(uint32_t cp) {
        if (!gui_open) return false;
        if (cmd_focused && cmd_text.size() < 200) {
            if (cmd_cursor > cmd_text.size()) cmd_cursor = cmd_text.size();
            std::string tmp;
            append_cp_utf8(tmp, cp);
            cmd_text.insert(cmd_cursor, tmp);
            cmd_cursor += tmp.size();
            return true;
        }
        if (bar_focus >= 1 && bar_focus <= 3) {
            std::string* f = (bar_focus == 1) ? &bar_x : (bar_focus == 2 ? &bar_y : &bar_z);
            if (f->size() < 12 && (cp == '-' || (cp >= '0' && cp <= '9'))) f->push_back((char)cp);
            return true;
        }
        if (search_focused && search_text.size() < 32) {
            append_cp_utf8(search_text, cp);
            return true;
        }
        return true;
    }
};
