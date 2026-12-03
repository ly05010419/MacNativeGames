import Foundation
import SwiftUI

/// The texts and colours the game cases show, shared by the Mac Launcher and the iPhone / iPad Launcher
/// (ios/ copies this file with CoverFlow.swift, CaseDetail.swift, CaseAmounts.swift, CoverArt.swift and
/// CoverFlowTrace.swift): the same cases on both. Only Foundation and SwiftUI here.
/// The games both Launchers show: the same cases in the same order on the Mac and the iPhone / iPad (user 2026-11-19:
/// "统一 b 两边数量一样", "顺序也一样"), one list here, read by HomePage.games and the iPhone's Games.all. A game
/// without an iPhone / iPad build shows there too, its platforms line naming where it plays, and no start button.
enum GameCatalog {
    static let all = ["oot", "totk", "botw", "eow", "odyssey", "dkb", "acnh", "pkp", "dread", "tmnt",   // Donkey Kong ahead of Animal Crossing (user 2026-11-20: "大金刚 往前一格")
                      "xc3", "kirby", "mvdk", "wonder",   // user 2026-12-01: "加入 建议第一批", after the ten; Mac only, no iPhone / iPad build
                      "ssbu", "ot0", "ori",   // user 2026-12-01: "第一档 加入", after those; Mac only too
                      "pokesv", "pla", "unicorn", "by3", "alc", "lm3", "p5r",   // the third batch (2026-12-01), after those
                      "hwde"]   // this repository's own port (epic HWDE, 2026-12-03): Mac only, and its pages are Storage and Saves
    /// The ones with an iPhone / iPad build in this repository (games/totk/ios: totk, botw, dkb, pkp; games/oot/ios;
    /// games/dread/ios; games/tmnt/ios; the ports of games/totk/ios/tools/build_port_ipa.py: odyssey, acnh, pla): the
    /// iPhone Launcher looks for their apps (their URL schemes). Not Persona 5 Royal: its games/p5r/ios build stops
    /// before it packs anything (its shader seed tool is not written yet).
    static let onIPhone = ["oot", "totk", "botw", "odyssey", "dkb", "acnh", "pkp", "dread", "tmnt", "pla"]
}

extension T {
    static let zh = (Locale.preferredLanguages.first ?? "en").hasPrefix("zh")
    static func s(_ en: String, _ cn: String) -> String { zh ? cn : en }

    #if os(macOS)
    static let turnBack = s("Click outside or press Esc to turn it back", "点盒子外面或按 Esc 翻回")
    #else
    static let turnBack = s("Tap outside to turn it back", "点盒子外面翻回")
    #endif

    static func gameName(_ g: String) -> String {
        switch g {
        case "oot": return s("Zelda: Ocarina of Time", "塞尔达传说 时之笛")
        case "totk": return s("Zelda: Tears of the Kingdom", "塞尔达传说 王国之泪")
        case "botw": return s("Zelda: Breath of the Wild", "塞尔达传说 旷野之息")
        case "dkb": return s("Donkey Kong Bananza", "大金刚 Bananza")
        case "pkp": return s("Pokémon Pokopia", "宝可梦 Pokopia")
        case "acnh": return s("Animal Crossing: New Horizons", "集合啦！动物森友会")
        case "eow": return s("Zelda: Echoes of Wisdom", "塞尔达传说 智慧的再现")
        case "odyssey": return s("Super Mario Odyssey", "超级马力欧 奥德赛")
        case "dread": return s("Metroid Dread", "密特罗德 生存恐惧")
        case "tmnt": return s("TMNT: Shredder's Revenge", "忍者神龟：施莱德的复仇")
        case "xc3": return s("Xenoblade Chronicles 3", "异度神剑3")
        case "kirby": return s("Kirby and the Forgotten Land", "星之卡比 探索发现")
        case "mvdk": return s("Mario vs. Donkey Kong", "马力欧 vs. 大金刚")
        case "hwde": return s("Hyrule Warriors: Definitive Edition", "塞尔达无双 终极版")
        case "wonder": return s("Super Mario Bros. Wonder", "超级马力欧兄弟 惊奇")
        case "ssbu": return s("Super Smash Bros. Ultimate", "任天堂明星大乱斗 特别版")
        case "ot0": return s("Octopath Traveler 0", "歧路旅人0")
        case "ori": return s("Ori and the Blind Forest: Definitive Edition", "奥日与黑暗森林 终极版")
        case "pokesv": return s("Pokémon Violet", "宝可梦 紫")
        case "pla": return s("Pokémon Legends: Arceus", "宝可梦传说 阿尔宙斯")
        case "unicorn": return s("Unicorn Overlord", "圣兽之王")
        case "by3": return s("Bayonetta 3", "猎天使魔女3")
        case "alc": return s("Astral Chain", "异界锁链")
        case "lm3": return s("Luigi's Mansion 3", "路易吉洋馆3")
        case "p5r": return s("Persona 5 Royal", "女神异闻录5 皇家版")
        default: return g
        }
    }
    static func gamePlatforms(_ g: String) -> String {
        switch g {
        case "totk": return "Mac · iPhone · iPad · Vision Pro"
        case "botw": return "Mac · iPhone · iPad"
        case "oot": return "Switch 2 · Mac"
        case "acnh": return s("Mac · experimental", "Mac · 实验性")
        case "eow": return s("Mac · early", "Mac · 早期")
        case "odyssey": return s("Mac · early", "Mac · 早期")
        case "dread": return "Mac · iPhone · iPad"
        case "tmnt": return s("Mac · iPad · early", "Mac · iPad · 早期")
        case "xc3", "kirby", "mvdk", "wonder", "ssbu", "ot0", "ori",
             "pokesv", "pla", "unicorn", "by3", "alc", "lm3", "p5r": return s("Mac · early", "Mac · 早期")
        case "hwde": return s("Mac · early", "Mac · 早期")
        default: return s("Switch 2 · Mac · early", "Switch 2 · Mac · 早期")
        }
    }
    static func gameColors(_ g: String) -> [Color] {
        switch g {
        case "oot": return [Color(red: 0.16, green: 0.42, blue: 0.30), Color(red: 0.05, green: 0.18, blue: 0.14)]
        case "totk": return [Color(red: 0.20, green: 0.55, blue: 0.62), Color(red: 0.06, green: 0.20, blue: 0.30)]
        case "botw": return [Color(red: 0.35, green: 0.45, blue: 0.62), Color(red: 0.10, green: 0.14, blue: 0.24)]
        case "hwde": return [Color(red: 0.52, green: 0.22, blue: 0.20), Color(red: 0.20, green: 0.07, blue: 0.08)]
        case "dkb": return [Color(red: 0.85, green: 0.42, blue: 0.12), Color(red: 0.40, green: 0.12, blue: 0.08)]
        case "odyssey": return [Color(red: 0.86, green: 0.20, blue: 0.18), Color(red: 0.30, green: 0.06, blue: 0.10)]
        case "eow": return [Color(red: 0.55, green: 0.42, blue: 0.78), Color(red: 0.16, green: 0.12, blue: 0.30)]
        case "acnh": return [Color(red: 0.36, green: 0.72, blue: 0.62), Color(red: 0.10, green: 0.32, blue: 0.30)]
        case "dread": return [Color(red: 0.88, green: 0.45, blue: 0.10), Color(red: 0.30, green: 0.08, blue: 0.06)]
        case "tmnt": return [Color(red: 0.30, green: 0.66, blue: 0.22), Color(red: 0.08, green: 0.22, blue: 0.10)]
        case "xc3": return [Color(red: 0.30, green: 0.56, blue: 0.82), Color(red: 0.07, green: 0.14, blue: 0.32)]
        case "kirby": return [Color(red: 0.94, green: 0.50, blue: 0.68), Color(red: 0.40, green: 0.12, blue: 0.26)]
        case "mvdk": return [Color(red: 0.74, green: 0.28, blue: 0.22), Color(red: 0.26, green: 0.10, blue: 0.08)]
        case "wonder": return [Color(red: 0.96, green: 0.72, blue: 0.20), Color(red: 0.42, green: 0.22, blue: 0.06)]
        case "ssbu": return [Color(red: 0.62, green: 0.62, blue: 0.68), Color(red: 0.14, green: 0.14, blue: 0.20)]
        case "ot0": return [Color(red: 0.78, green: 0.62, blue: 0.36), Color(red: 0.28, green: 0.18, blue: 0.10)]
        case "ori": return [Color(red: 0.36, green: 0.62, blue: 0.92), Color(red: 0.06, green: 0.10, blue: 0.28)]
        case "pokesv": return [Color(red: 0.58, green: 0.32, blue: 0.80), Color(red: 0.18, green: 0.08, blue: 0.30)]
        case "pla": return [Color(red: 0.72, green: 0.76, blue: 0.58), Color(red: 0.22, green: 0.24, blue: 0.16)]
        case "unicorn": return [Color(red: 0.84, green: 0.70, blue: 0.32), Color(red: 0.20, green: 0.14, blue: 0.32)]
        case "by3": return [Color(red: 0.74, green: 0.18, blue: 0.40), Color(red: 0.16, green: 0.04, blue: 0.10)]
        case "alc": return [Color(red: 0.22, green: 0.78, blue: 0.86), Color(red: 0.04, green: 0.16, blue: 0.24)]
        case "lm3": return [Color(red: 0.50, green: 0.86, blue: 0.54), Color(red: 0.08, green: 0.24, blue: 0.18)]
        case "p5r": return [Color(red: 0.92, green: 0.12, blue: 0.12), Color(red: 0.10, green: 0.02, blue: 0.02)]
        default: return [Color(red: 0.45, green: 0.70, blue: 0.35), Color(red: 0.14, green: 0.32, blue: 0.16)]
        }
    }
}
