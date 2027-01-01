/* Chinese names for the cheats of the files the 金手指 page downloads (user 2026-12-04: "支持中文吗？" → "做"). The cheat
   files name their cheats in English; the page shows these names when the UI is Chinese, the file's own name beside
   them, and the file's own name alone for a cheat this table does not know. The names are ours (translated here); no
   cheat code is copied in.

   Matched by the build id and the name without its number ("№ 1. Inf. Health" → "Inf. Health"), so a file whose
   numbers shift keeps its names. A new file: add its build id's rows. */
#pragma once
#include <string.h>

typedef struct { const char *bid, *name, *zh; } CheatNameZh;

#define V143 "277178B7DBA1B6D4"   /* 1.4.3 (MyNXCheats 277178B7DBA1B6D4.txt) */
#define TK2 "6FC84352F8FF2990"   /* NS2 Edition 1.4.3 (NicolasV15/Switch2-cheats cheats/totk2/6FC84352F8FF2990.txt) */
static const CheatNameZh cheat_names_zh[] = {
    {TK2, "The Legend of Zelda: Tears of the Kingdom NS2 v1.4.3 TID=0400F2C0115B6001 BID=6FC84352F8FF2990", "塞尔达传说 王国之泪 NS2 版 1.4.3"},
    {V143, "The Legend of Zelda: Tears of the Kingdom v720896 TID=0100F2C0115B6000 BID=277178B7DBA1B6D4", "塞尔达传说 王国之泪 1.4.3"},
    {V143, "Restore Code (Use after unchecking any cheats below)", "恢复代码（关掉下面的金手指之后用）"},
    {V143, "Link", "林克"},
    {V143, "Inf. Health", "无限血量"},
    {V143, "Inf. Stamina", "无限精力"},
    {V143, "Inf. Stamina (Use Only For Master Sword Quest)", "无限精力（只在拔大师剑的任务里用）"},
    {V143, "Inf. Battery", "无限电池"},
    {V143, "Inf. Horse Stamina", "马无限体力"},
    {V143, "Stealth Mode", "隐身模式"},
    {V143, "Perfect Thermometer (No Fire, Heat, Cold)", "恒温（不怕火、热、冷）"},
    {V143, "Ignore Gloom Effects", "不受瘴气影响"},
    {V143, "Combat", "战斗"},
    {V143, "Instant Companion Skills (No CDs)", "贤者技能没有冷却"},
    {V143, "Faster Weapon Charge", "武器蓄力更快"},
    {V143, "Faster Bow Charge", "拉弓更快"},
    {V143, "Quickfire Bow", "弓连射"},
    {V143, "Damage Multiplier (2x)", "伤害 ×2"},
    {V143, "Damage Multiplier (4x)", "伤害 ×4"},
    {V143, "Damage Multiplier (10x)", "伤害 ×10"},
    {V143, "Damage Multiplier (30x)", "伤害 ×30"},
    {V143, "Movement", "移动"},
    {V143, "Hold (X) Moon Jump", "按住 X 一直往上跳"},
    {V143, "Glider Speed (1.5x) (Hold A)", "滑翔速度 ×1.5（按住 A）"},
    {V143, "Glider Speed (2.0x) (Hold A)", "滑翔速度 ×2（按住 A）"},
    {V143, "Glider Speed (3.0x) (Hold A)", "滑翔速度 ×3（按住 A）"},
    {V143, "Glider Speed (3.8x) (Hold A)", "滑翔速度 ×3.8（按住 A）"},
    {V143, "Movement Speed (2x)", "移动速度 ×2"},
    {V143, "Movement Speed (3x)", "移动速度 ×3"},
    {V143, "Movement Speed (10x)", "移动速度 ×10"},
    {V143, "Dive Boost", "俯冲加速"},
    {V143, "Jump Higher", "跳得更高"},
    {V143, "Default Movement is Running", "默认是跑"},
    {V143, "Default Movement is Walking", "默认是走"},
    {V143, "Inventory", "物品"},
    {V143, "Items x999", "物品 ×999"},
    {V143, "Free Shopping", "买东西不花钱"},
    {V143, "Inf. Equipment Durability", "装备不会坏"},
    {V143, "Inf. Arrow(s)", "无限箭"},
    {V143, "Inf. Zonai Devices", "无限左纳乌装置"},
    {V143, "Inf. Zonai Device Duration (No Blink + Despawn)", "左纳乌装置一直有效（不闪、不消失）"},
    {V143, "Inf. Food Items", "料理吃不完"},
    {V143, "Inf. Food Buff Timer", "料理效果不消失"},
    {V143, "Inf. Amiibo Usage", "amiibo 无限次使用"},
    {V143, "Map", "地图"},
    {V143, "Show All Shrine and Cave Locations", "显示所有神庙和洞窟"},
    {V143, "Show All Korok Seed Locations (Must Zoom In)", "显示所有呀哈哈（要把地图放大）"},
    {V143, "Show all All Shrine And Roots", "显示所有神庙和根"},
    {V143, "Show all All Skyview Towers", "显示所有空中瞭望台"},
    {V143, "Show all Tears of the Dragon", "显示所有龙之泪"},
    {V143, "Show all Devil Statue", "显示所有恶魔像"},
    {V143, "Show all village and Stable", "显示所有村庄和驿站"},
    {V143, "Show all venue not visited", "显示所有还没去过的地点"},
    {V143, "Show all caves, Wells And Chasm", "显示所有洞窟、井和深穴"},
    {V143, "Show all Great Fairy", "显示所有大妖精"},
    {V143, "Show all Miskos treasure", "显示所有米斯可的宝藏"},
    {V143, "Show all old map", "显示所有古老地图"},
    {V143, "Show all Five Great Temples", "显示五座神殿"},
    {V143, "Show all All Zonai Device Dispenser", "显示所有左纳乌装置贩卖机"},
    {V143, "Show all game field and restaurant", "显示所有游戏场地和餐馆"},
    {V143, "Misc", "其他"},
    {V143, "Remove 21 Zonai Device Spawn Limit", "去掉左纳乌装置最多 21 个的上限"},
    {V143, "Time Stop", "时间停止"},
    {V143, "Time Resume", "时间恢复"},
    {V143, "Time RW (ZL+R3Left)", "时间倒流（ZL + 右摇杆向左）"},
    {V143, "Time FF (ZL+R3Right)", "时间快进（ZL + 右摇杆向右）"},
    {V143, "2x Longer Days", "一天变长 2 倍"},
    {V143, "3x Longer Days", "一天变长 3 倍"},
    {V143, "4x Longer Days", "一天变长 4 倍"},
    {V143, "Add 60 Seconds To Mission Timer (L3+R3)", "任务计时加 60 秒（L3 + R3）"},
    {V143, "Handheld 480p", "掌机模式 480p"},
    {V143, "Handheld 540p", "掌机模式 540p"},
    {V143, "Handheld 612p", "掌机模式 612p"},
    {V143, "Handheld 648p", "掌机模式 648p"},
    {V143, "Default Handheld 720p", "掌机模式 720p（原来的）"},
    {V143, "Docked 720p", "底座模式 720p"},
    {V143, "Docked 810p", "底座模式 810p"},
    {V143, "Default Docked 1080p", "底座模式 1080p（原来的）"},
    {V143, "Environment", "环境"},
    {V143, "Disable Fog", "去掉雾"},
    {V143, "ReEnable Fog", "恢复雾"},
    {V143, "Instant Bloodmoon", "立刻血月"},
    {V143, "This set of cheats is created by All Credited, enjoy!", "这套金手指由各位作者制作，玩得开心！"},
};
#undef V143
#undef TK2

/* "№ 1. Inf. Health", "№17. Hold (X) Moon Jump": the name after "№<digits>." and its spaces; any other name as it is. */
static inline const char *cheat_name_unnumbered(const char *name) {
    const char *p = name;
    if (strncmp(p, "\xE2\x84\x96", 3)) return name;   /* № */
    p += 3;
    while (*p == ' ') p++;
    if (*p < '0' || *p > '9') return name;
    while (*p >= '0' && *p <= '9') p++;
    if (*p != '.') return name;
    p++;
    while (*p == ' ') p++;
    return p;
}
/* The Chinese name of a cheat of build bid, or NULL. */
static inline const char *cheat_name_zh(const char *bid, const char *name) {
    const char *bare = cheat_name_unnumbered(name);
    for (size_t i = 0; i < sizeof cheat_names_zh / sizeof *cheat_names_zh; i++)
        if (!strcmp(cheat_names_zh[i].bid, bid) && !strcmp(cheat_names_zh[i].name, bare)) return cheat_names_zh[i].zh;
    if (!strcmp(bid, "6FC84352F8FF2990"))
        for (size_t i = 0; i < sizeof cheat_names_zh / sizeof *cheat_names_zh; i++)
            if (!strcmp(cheat_names_zh[i].bid, "277178B7DBA1B6D4") && !strcmp(cheat_names_zh[i].name, bare)) return cheat_names_zh[i].zh;
    return NULL;
}
