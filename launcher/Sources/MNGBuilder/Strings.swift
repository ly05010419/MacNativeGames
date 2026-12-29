import Foundation
import SwiftUI

/// Every visible text, in Chinese when the Mac's first language is Chinese, else English. The games' names, platforms
/// and colours, `s` and `zh` are in GameStrings.swift, which the iPhone / iPad Launcher (ios/) shares.
enum T {
    static let title = "MNG Launcher"
    static let dropHere = s("Drop your game files here", "把游戏文件拖到这里")
    static let dropHint = s("The game (XCI, NSP or a Switch 2 dump folder), its update, prod.keys and, for an NSP, your firmware folder. A whole folder works too. Nothing is copied.",
                            "游戏本体（XCI、NSP 或 Switch 2 的游戏文件夹）、更新、prod.keys；NSP 还要固件文件夹。整个文件夹拖进来也行。文件不会被复制。")
    static let choose = s("Choose Files…", "选择文件…")
    static let clear = s("Clear", "清空")
    static let files = s("Files", "文件")
    static let build = s("Build and Play", "打包并游玩")
    static let rebuild = s("Build Again", "重新打包")
    static let startGame = s("Start game", "启动游戏")
    static let startedApp = s("The game is starting.", "游戏已启动。")
    static let cancel = s("Cancel", "停止")
    static let showInFinder = s("Show in Finder", "在访达中显示")
    static let openLog = s("Open Log", "打开日志")
    static let copyError = s("Copy Error", "拷贝错误")
    static let settings = s("Folders", "文件夹")
    static let output = s("Apps go to", "App 放在")
    static let work = s("Work folders in", "工作目录放在")
    static let change = s("Change…", "更改…")
    /// Step 3's place (user 2026-11-17: "让用户 自己选择位置 不要有默认位置 … 自动生成app目录和build目录").
    static let location = s("Location", "位置")
    static let chooseLocation = s("Choose a Location…", "选择位置…")
    static let locationNone = s("Not chosen yet", "还没选")
    static let locationHint = s("Choose a folder for this game. The app goes into its app folder, the build's work files into its build folder; both are made when the build starts.",
                                "选一个文件夹放这个游戏：App 放进它里面的 app 文件夹，打包的中间文件放进 build 文件夹，开始打包时自动建好。")
    static let locationNeeded = s("Step 3: choose a location first", "第三步：先选一个位置")
    static func locationParts(_ app: String, _ work: String) -> String { zh ? "App：\(app)\n中间文件：\(work)" : "App: \(app)\nWork files: \(work)" }
    static func updatesInPlace(_ app: String) -> String {
        zh ? "这个游戏已经装在 \(app)，会原地更新，用它自己记录的工作目录；不用选位置。" : "This game is installed at \(app) and is updated where it is, with the work folder it records; no location needed."
    }
    /// The window's title with the Launcher's version (user 2026-11-21: "version信息 放在 窗口 title 上 MNG Launcher -
    /// 1.1.2", "title 支持 中文", then "都改名 叫 MNG 游戏安装器"; App.swift windowTitle): a release's version, or a checkout's build
    /// and its commit.
    static let windowName = s("MNG Launcher", "MNG 游戏安装器")   // the title and the home page's heading ("都改名 叫 MNG 游戏安装器")
    /// After a release's version, the number of the code its jobs run with, once known (user 2026-12-29: "launcher标题 要求 显示
    /// 代码的 version"): "MNG 游戏安装器 - 1.3.1 · 代码 3460". A code update changes it, the version stays.
    static func windowTitle(release: Bool, version: String, commit: String, code: Int?) -> String {
        guard release else { return "\(windowName) - " + s("development build \(commit)", "开发版 \(commit)") }
        return "\(windowName) - \(version)" + (code.map { $0 > 0 ? s(" · code \($0)", " · 代码 \($0)") : "" } ?? "")
    }
    /// The button at the window's bottom right that shows this version's changes (WhatsNew.swift; user 2026-11-21:
    /// "添加一个新按钮 叫做 what's new").
    static let whatsNew = s("What's New", "新功能")   // Apple's own Chinese for it (user 2026-11-21: "取个中文名字")
    static let whatsNewHelp = s("What this MNG Launcher brings", "这一版 MNG Launcher 有什么更新")
    static let whatsNewClose = s("Cancel", "取消")   // user 2026-11-21: "好的 叫 取消" (after "叫 好的")
    static let whatsNewUpdate = s("Update", "更新")   // only when a newer MNG Launcher is out
    static let whatsNewNoNotes = s("This version came without update notes.", "这个新版本没有附带更新说明。")
    static let thisUpdate = s("This Update", "这次更新")   // the sheet's title with no newer Launcher: this version's notes
    // The Launcher's own update (LauncherUpdate.swift; user 2026-11-18: "点一下就自动下载、替换、重开"), started from the
    // 新功能 sheet's 更新 since 2026-11-21
    static let updateHelp = s("Downloads the new MNG Launcher, puts it in this one's place and opens it again",
                              "下载新版 MNG Launcher，替换这一个，然后重新打开")
    static let updateBlocked = s("A build or a game's update is running: update MNG Launcher when it has ended",
                                 "正在打包或更新游戏：结束后再更新 MNG Launcher")
    static func updateProgress(_ phase: LauncherUpdate.Phase) -> String {
        switch phase {
        case .downloading(let part): return zh ? "正在下载 \(Int(part * 100))%" : "Downloading \(Int(part * 100))%"
        case .verifying: return s("Checking the signature…", "正在核对签名…")
        case .installing: return s("Opening the new one…", "正在打开新版…")
        default: return s("Looking for the release…", "正在查找新版…")
        }
    }
    static let updateFailed = s("The update did not finish.", "更新没有完成。")
    static let updateNoScript = s("This MNG Launcher carries no updater.", "这个 MNG Launcher 不带更新程序。")
    static let updateNotReplaced = s("The last update could not put the new MNG Launcher in place; this is still the old one. Try again, or download it.",
                                     "上次更新没能把新版 MNG Launcher 放到位，现在还是原来的版本。可以再试一次，或者手动下载。")
    static let updateManual = s("Download it", "手动下载")
    // New code without a new MNG Launcher (CodeUpdate.swift; user 2026-12-22: "用户极速更新就能下载代码用")
    static func codeStep(_ step: CodeNews.Step?) -> String {
        func mb(_ bytes: Int) -> String { String(format: "%.1f", Double(bytes) / 1_000_000) }
        switch step?.state {
        case "downloading":
            let (done, total) = (mb(step?.done ?? 0), mb(step?.total ?? 0))
            return zh ? "正在下载最新代码：\(done) / \(total) MB" : "Downloading the newest code: \(done) of \(total) MB"
        case "waiting": return s("Waiting for the newest code, which another job is getting…", "另一个任务正在取最新代码，等它取完…")
        case "installing": return s("Putting the newest code in place…", "正在装最新代码…")
        default: return s("Looking for the newest code…", "正在查找最新代码…")
        }
    }
    static let codeTaken = s("The newest code is here: updates and builds use it from now on.", "最新代码装好了：以后更新和打包都用它。")
    static let codeNotNewer = s("This Mac already has this code or newer.", "这台 Mac 上的代码已经是它或更新的，不用再装。")
    static let codeFailed = s("The newest code could not be put in place.", "没能装上最新代码。")
    static let codeOfCheckout = s("This Launcher was built from a checkout and runs its code: update the checkout instead.",
                                  "这个 Launcher 是从源码目录编出的，用的是那里的代码：请更新源码目录。")
    static let codeWhileUpdating = s("MNG Launcher is updating itself: drop the file again once it has.", "MNG Launcher 正在更新自己：更新完再把文件拖进来。")
    static func codeUpdateOf(_ day: Date?) -> String {
        guard let day else { return s("Update", "更新") }
        let format = DateFormatter()
        format.locale = Locale(identifier: zh ? "zh_CN" : "en_US")
        format.setLocalizedDateFormatFromTemplate("MMMd")
        return zh ? "\(format.string(from: day))的更新" : "Update of \(format.string(from: day))"
    }
    static let codeHow = s("Updating or building a game downloads and uses them.", "更新或打包游戏时，会自动下载并用上这些更新。")
    static let thisMac = s("This Mac", "这台 Mac")
    static let fix = s("Fix", "修复")
    static let recheck = s("Check Again", "重新检查")
    static let blocked = s("Not ready", "还不能打包")
    static let ready = s("Ready to build", "可以打包")
    static let building = s("Building", "正在打包")
    static let doneOK = s("Done. The game was opened.", "打包完成，已打开游戏。")   // play() does not wait: no "…ing" left on the page
    static let failed = s("The build stopped", "打包停下了")
    static let cancelled = s("Cancelled. Build again to go on where it stopped.", "已停止。再按一次打包会从停下的地方接着做。")
    static let cancelling = s("Stopping…", "正在停止…")
    static let log = s("Log", "日志")
    static let firstBuild = s("The first build of this kind on this Mac: how many steps and how long are not known yet.",
                              "这台 Mac 第一次做这种打包：还不知道一共几步、要多久。")
    static let noRepo = s("This app does not know its MacNativeGames folder: make it again with mac/make_app.py (MNG-Launcher).",
                          "这个 App 不知道 MacNativeGames 源码在哪：用 MNG-Launcher 的 mac/make_app.py 重新生成它。")
    static let existing = s("Already built", "已经打包过")
    /// A built game's own pages, opened under its card (Tears of the Kingdom and Breath of the Wild: tools/builder's games).
    static let gamePages: [(String, String)] = [("settings", s("Settings", "设置")), ("mods", s("Mods", "模组")),
                                                ("controls", s("Controls", "按键")), ("storage", s("Storage", "存储")),
                                                ("saves", s("Saves", "存档"))]
    // the terminal page (TerminalTab.swift)
    static let terminal = s("AI helper", "AI问题助手")   // the games page's button to the terminal page (user 2026-11-15)
    static let askClaude = s("Ask Claude", "问 Claude")
    static let askCodex = s("Ask Codex", "问 Codex")
    static let askAI = s("Ask the AI", "让 AI 看看")
    static let sendPR = s("Send a PR to the author", "提交 PR 给作者")
    static let sendPRHelp = s("The AI turns the fix made on this Mac into a pull request and shows it to you before sending.",
                              "AI 把这台 Mac 上修好的问题整理成 PR，发之前先给你看。")
    // the user's words, 2026-11-15
    static let terminalIntro = s("Any problem, a build error, an error while the game runs and so on, can be solved here with the built-in AI helper.",
                                 "遇到任何问题，包括打包错误、游戏运行时的错误等等，这里可以用内置 AI 助手解决。")
    static let backToGames = s("Games", "游戏")
    static let homeSubtitle = s("Your games, built from your own files and running natively on this Mac.", "你的游戏，用你自己的文件打包，直接在这台 Mac 上原生运行。")
    static let findingApps = s("Looking for your built games…", "正在查找已打包的游戏…")
    static func appsScanFailed(_ e: String) -> String { s("Could not look for built games: \(e)", "查找已打包的游戏失败：\(e)") }
    /// A game's version as people write it: Switch 2 games record only the update number (Ocarina of Time: 131072,
    /// the "[v131072]" of its update package), so a number alone is shown as "v131072"; "1.4.3" stays as it is.
    static func version(_ v: String?) -> String {
        guard let v, !v.isEmpty else { return "" }
        return v.allSatisfy(\.isNumber) ? "v\(v)" : v
    }
    static let addGame = s("Add this game", "添加这个游戏")
    // a case's back (scheme A, user 2026-11-17): a game not built yet, and the hint under every back
    static let notBuiltYet = s("Not built yet. A build takes three steps:", "还没打包。打包分三步：")
    static func addGameHelp(_ name: String) -> String { s("Build \(name) from your own files", "用你自己的文件打包\(name)") }
    static let anyGame = s("Any game", "不限游戏")
    static func buildingFor(_ name: String) -> String { s("Build \(name)", "打包\(name)") }
    static func otherGameDropped(_ name: String) -> String { s("These files are \(name), not the game chosen on the first page.", "这些文件是\(name)，不是首页选的那个游戏。") }
    static func filesFor(_ g: String) -> String {
        switch g {
        case "totk": return s("Drop the base game (XCI or NSP) and the 1.4.3 update (NSP); an NSP base also needs your unpacked firmware folder.", "拖入游戏本体（XCI 或 NSP）和 1.4.3 更新（NSP）；本体是 NSP 时还要解开的固件文件夹。")
        case "botw": return s("Drop the 1.6.0 card image (XCI), or the base NSP with the 1.9.0 update and its DLC, and a firmware or shared-fonts folder.", "拖入 1.6.0 卡带（XCI），或本体 NSP 加 1.9.0 更新和 DLC，再加固件或系统字体文件夹。")
        case "oot": return s("Drop the Switch 2 dump folder (or the .nup package) and a shared-fonts folder.", "拖入 Switch 2 的游戏文件夹（或 .nup 包）和系统字体文件夹。")
        case "fefw": return s("Drop the .nup package, or the Switch 2 dump folder with its updates/ folder.", "拖入 .nup 包，或带 updates/ 文件夹的 Switch 2 游戏文件夹。")
        case "odyssey": return s("Drop the game with update 1.3.0 or 1.4.1 (a combined XCI or NSP, or the base NSP and the update NSP), and your firmware or the shared-fonts folder of an earlier build.", "拖入带 1.3.0 或 1.4.1 更新的游戏（合并的 XCI 或 NSP，或本体 NSP 加更新 NSP），以及固件或以前打包留下的系统字体文件夹。")
        case "eow": return s("Drop the base game (XCI or NSP), the 1.1.0 update (NSP), and your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（XCI 或 NSP）、1.1.0 更新（NSP），以及固件或以前打包留下的系统字体文件夹。")
        case "acnh": return s("Drop the base game (NSP), the 3.0.3 update (NSP), any of the three add-ons, and your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（NSP）、3.0.3 更新（NSP）、需要的追加内容，以及固件或以前打包留下的系统字体文件夹。")
        case "dkb": return s("Drop the .nup package, or the Switch 2 dump folder with its updates/ folder.", "拖入 .nup 包，或带 updates/ 文件夹的 Switch 2 游戏文件夹。")
        // the .nup alone: its one package holds the 1.4.3 program, the RomFS with the upgrade pack's files; no dump folder
        // of this edition has been built (build_app.py main_ns2 wants updates/0 in one)
        case "tk2": return s("Drop the .nup package of the Nintendo Switch 2 Edition (1.4.3).", "拖入 Nintendo Switch 2 Edition 的 .nup 包（1.4.3）。")
        // the .nup alone: the 1.9.0 program, the upgrade pack and the Expansion Pass, all three packages
        case "bw2": return s("Drop the .nup package of the Nintendo Switch 2 Edition (1.9.0 with the Expansion Pass).", "拖入 Nintendo Switch 2 Edition 的 .nup 包（1.9.0，带扩充票）。")
        case "xc3": return s("Drop the base game (NSP), with the 2.2.1 update (NSP) and any Expansion Pass add-ons for 2.2.1, and your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（NSP），要 2.2.1 就加 2.2.1 更新（NSP）和需要的扩充票追加内容，以及固件或以前打包留下的系统字体文件夹。")
        case "kirby": return s("Drop the base game 1.0.0 (XCI or NSP; updates are not supported yet); an NSP also needs your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体 1.0.0（XCI 或 NSP；还不支持更新）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "mvdk": return s("Drop the base game (XCI or NSP) and the 1.0.1 update (NSP); an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（XCI 或 NSP）和 1.0.1 更新（NSP）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "wonder": return s("Drop the base game (XCI or NSP), with the 1.2.1 update (NSP) for 1.2.1; an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（XCI 或 NSP），要 1.2.1 就加 1.2.1 更新（NSP）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "ssbu": return s("Drop the base game (XCI or NSP), the 13.0.2 or 13.0.5 update (NSP) and any add-ons you own; an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（XCI 或 NSP）、13.0.2 或 13.0.5 更新（NSP）和你有的追加内容；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "ot0": return s("Drop the base game (XCI or NSP) and the 1.0.3, 1.0.4 or 1.0.5 update (NSP); no fonts are needed.", "拖入游戏本体（XCI 或 NSP）和 1.0.3、1.0.4 或 1.0.5 更新（NSP）；不需要字体。")
        case "ori": return s("Drop the card image holding 1.0.1, or the base game NSP with the 1.0.1 update (NSP); an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入带 1.0.1 的卡带镜像，或本体 NSP 加 1.0.1 更新（NSP）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "pokesv": return s("Drop the base game 1.0.0 (XCI or NSP) and the 4.0.0 update (NSP); an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体 1.0.0（XCI 或 NSP）和 4.0.0 更新（NSP）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "pla": return s("Drop the card image holding 1.1.1, or the base game (XCI or NSP) with the 1.1.1 update (NSP); no fonts are needed.", "拖入带 1.1.1 的卡带镜像，或游戏本体（XCI 或 NSP）加 1.1.1 更新（NSP）；不需要字体。")
        case "unicorn": return s("Drop the Asian release's base game (XCI or NSP), its 1.05 update (NSP) and either of its two add-ons; no fonts are needed.", "拖入亚洲版游戏本体（XCI 或 NSP）、1.05 更新（NSP）和它的两个追加内容（可选）；不需要字体。")
        case "by3": return s("Drop the base game (XCI or NSP) and the 1.2.0 update (NSP); no fonts are needed.", "拖入游戏本体（XCI 或 NSP）和 1.2.0 更新（NSP）；不需要字体。")
        case "alc": return s("Drop the card image holding 1.0.1, or the base game NSP with the 1.0.1 update (NSP); an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入带 1.0.1 的卡带镜像，或本体 NSP 加 1.0.1 更新（NSP）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "lm3": return s("Drop the base game (XCI or NSP) and the 1.2.0 update (NSP); an NSP base also needs your firmware or the shared-fonts folder of an earlier build.", "拖入游戏本体（XCI 或 NSP）和 1.2.0 更新（NSP）；本体是 NSP 时还要固件或以前打包留下的系统字体文件夹。")
        case "p5r": return s("Drop the base game 1.0.0 (XCI or NSP, not compressed) and the 1.0.2 update (NSP); no fonts are needed.", "拖入游戏本体 1.0.0（XCI 或 NSP，不能是压缩包）和 1.0.2 更新（NSP）；不需要字体。")
        case "mk8dx": return s("Drop the base game (NSP or XCI, not compressed), the 4.0.1 update (NSP), the Booster Course Pass if you have it, and your unpacked firmware folder (the game needs its Mii parts).", "拖入游戏本体（NSP 或 XCI，不能是压缩包）、4.0.1 更新（NSP）、你有的话加上新增赛道通行证，以及解开的固件文件夹（游戏要用里面的 Mii 零件）。")
        case "ark": return s("Drop the 2.0.15 card image (XCI, with DLCs) or base game + 2.0.15 update (NSP) and any DLC NSPs; no fonts are needed.", "拖入 2.0.15 卡带镜像（XCI，可含 DLC），或本体加 2.0.15 更新（NSP）及任意 DLC（NSP）；不需要字体。")
        case "splr": return s("Drop the .nup package (1.1.0), or the Switch 2 dump folder with its updates/ folder.", "拖入 .nup 包（1.1.0），或带 updates/ 文件夹的 Switch 2 游戏文件夹。")
        case "jamboree": return s("Drop the base game (XCI or NSP) and the 2.3.0 update (NSP).", "拖入游戏本体（XCI 或 NSP）和 2.3.0 更新（NSP）。")
        default: return s("Drop the Switch 2 dump folder with its updates/ folder.", "拖入带 updates/ 文件夹的 Switch 2 游戏文件夹。")
        }
    }
    static func startedBy(_ who: String) -> String { s("Started from \(who); Cancel stops it.", "从 \(who) 开始的；“停止”可以停掉它。") }
    static let notYet = s("This page is being moved here from the old window.", "这一页正在从旧窗口搬过来。")
    static let starting = s("Starting the game…", "正在启动游戏…")
    static let started = s("Started with these settings.", "已按这些设置启动。")
    static func startedWithout(_ held: [String]) -> String {
        s("Started, without: ", "已启动，但这次没用：") + held.joined(separator: ", ")
    }
    static func gpu(_ g: String) -> String {
        switch g {
        case "checking": return s("Checking the GPU for MetalFX frame interpolation…", "正在检查显卡是否支持 MetalFX 补帧…")
        case "yes": return s("This GPU has MetalFX frame interpolation.", "这块显卡支持 MetalFX 补帧。")
        case "no": return s("This GPU has no MetalFX frame interpolation: Play starts the game without it.",
                            "这块显卡不支持 MetalFX 补帧：点游玩时这次不用补帧。")
        default: return s("The GPU could not be checked: frame interpolation is used as chosen.", "没能检查显卡：补帧按所选的用。")
        }
    }
    static func updateButton(_ kind: String) -> String {
        switch kind {
        case "express": return s("Express update", "极速更新")
        case "fast": return s("Fast update", "快速更新")
        default: return s("Full build", "完整打包")
        }
    }
    static let updatedOK = s("Updated. The game was opened.", "更新完成，已打开游戏。")
    static let shadersDone = s("Shaders and pipelines updated.", "着色器和管线更新完成。")
    static let modInstalled = s("Installed, and the game was opened: pick a character on its 模型选择 settings page.",
                                "装好了，已打开游戏：到游戏设置的“模型选择”页换角色。")
    static let quickStart = s("Quick start", "快速启动")   // the card's button and the Build page's switch: one function
    static let quickStartHelp = s("Packs in minutes with the title menu's shaders and every compute, tile-read and mesh pipeline. The rest are translated when the game first uses them, so the first trip into the world is slow; Fill in shaders on the game's card makes it a full app later. A quick app always starts with every diagnostic on (game log, long frames, per-frame record, pipelines), in a run folder under Logs/MacNativeGames/diagnostics.",
                                  "几分钟就打好：带标题菜单的着色器和全部计算、读帧缓冲、网格管线。其余着色器在游戏第一次用到时现场翻译，所以第一次进世界会很慢；之后在游戏卡片上点“补全着色器”变成完整版。快速版启动时总是带全部诊断（游戏日志、长帧、逐帧记录、管线），记录在 Logs/MacNativeGames/diagnostics 下每局一个目录。")
    static let quickApp = s("Quick app: the title menu's shaders and the compute, tile-read and mesh pipelines; starts with every diagnostic on",
                            "快速版：带标题菜单的着色器和计算、读帧缓冲、网格管线；启动时带全部诊断")
    static let fillShaders = s("Fill in shaders", "补全着色器")
    // the card's memory saver switch (user 2026-11-16: "CheckBox 叫 开启省内存模式"; tools/builder_jobs/memory_saver.py)
    // how a case opens on the home page (CaseOpening; user 2026-11-19: "盒子 打开", "旧方案 保留 可以切换")
    static let caseOpening = s("A game case opens", "游戏盒子打开方式")
    static let caseOpeningBook = s("Its cover swings open, like a real case", "像真的盒子一样翻开封面")
    static let caseOpeningTurn = s("The whole case turns over", "整个盒子翻转")
    static let usageStats = s("Count me as an active player (anonymous)", "匿名统计活跃度")
    static let usageStatsHelp = s("Once a day the Launcher and each game send a random install id of this Mac, the program's name, the platform and its version, so the site can count daily, weekly and monthly players. Nothing else: no name, no account, no game file. The site keeps the id only as a salted hash and no IP address. Turning it off here stops it for the Launcher and every game of this Mac.",
                                  "Launcher 和每个游戏每天最多上报一次：这台 Mac 的随机安装号、程序名、平台和版本，用来统计日活、周活、月活和流失率。不发别的：没有名字、账号或游戏文件；网站只存安装号的加盐哈希，不存 IP。在这里关掉，Launcher 和这台 Mac 上的所有游戏都不再上报。")
    static let buildErrors = s("Send build errors to the developers", "打包出错时把错误记录发给开发者")
    static let buildErrorsHelp = s("When a build fails, the Launcher sends its error lines and the build's whole log (every step's), the game, the Launcher's version, macOS, the chip, the memory and the free disk space, so we can find and fix what stops builds. The report waits in ~/Library/Logs/MacNativeGames/build-errors until it can go. Before it leaves this Mac, your user name, the names of your disks and anything as long as a key are taken out; no game file and no key is sent. A cancelled build sends nothing.",
                                   "打包失败时，Launcher 会发送错误信息和这次打包的完整日志（每个步骤的），以及游戏、Launcher 版本、macOS、芯片、内存和剩余空间，用来找出并修好打包出错的原因。报告先存在 ~/Library/Logs/MacNativeGames/build-errors，能发时再发。发出之前会去掉你的用户名、磁盘名和所有像密钥那么长的字串；不发任何游戏文件和密钥。自己停止的打包不发送。")
    static let crashReports = s("Send game crashes to the developers", "游戏崩溃时把崩溃记录发给开发者")
    static let crashReportsHelp = s("When a game crashes, it writes the crash and everything it printed since it started (the last 8 MB at most; until then it stays in memory, nothing is written to the disk) to ~/Library/Logs/MacNativeGames/crashes, with a little of the memory the crashing code was working on (at most 128 KB; anything in it that reads as text is hidden). The Launcher sends new ones, with macOS's own crash report, when it starts and every ten minutes, so we can find and fix what makes games crash. Your user name, the names of your disks and anything as long as a key are taken out first; no save, no game file and no key is sent.",
                                    "游戏崩溃时，会把崩溃报告和开局以来打印的全部内容（最多最后 8 MB；平时只在内存里，不写盘）写进 ~/Library/Logs/MacNativeGames/crashes，还有出错的代码当时在用的一小段内存（最多 128 KB，里面像文字的内容都会遮掉）。Launcher 启动时和之后每 10 分钟把新的崩溃记录发出去，连同 macOS 自己的崩溃报告，用来找出并修好游戏崩溃的原因。发出前去掉你的用户名、磁盘名和所有像密钥那么长的字串；不发存档、游戏文件和密钥。")
    static let buildErrorSent = s("This error log was sent to the developers to improve the build (can be turned off in MNG Launcher › Settings…).", "这次的错误记录已自动发给开发者，用来改进打包（可以在 MNG Launcher › 设置… 里关掉）。")
    static let memorySaver = s("Memory saver mode", "开启省内存模式")
    static let memorySaverHelp = s("On (the default): only the title menu's pipelines and every compute, mesh and tile-read pipeline stay in memory after the warm-up; the rest come from the pipeline archive the first time they are drawn (a short hitch each time), and the memory saved shrinks the further you play. Off: every pipeline stays in memory, so nothing is fetched while you play. Counts from the game's next start; you can change it while the game runs.",
                                   "开（默认）：预热后只常驻标题菜单的管线和全部计算、网格、贴图读取管线，其余第一次画到时从管线存档取（每次会小卡一下），玩得越远省下的内存越少。关：全部管线常驻内存，游玩中不用临时从存档取。下次启动游戏时生效，游戏开着也能改。")
    static let memorySaverNext = s("Counts from the game's next start.", "下次启动游戏时生效。")
    // the card's diagnostics switch (user 2026-11-16: "诊断模式 也改成 CheckBox， 正常启动 可以带上 诊断模式")
    static let diagnostics = s("Diagnostic mode", "诊断模式")
    static let diagnosticsHelp = s("On: the normal start also writes every diagnostic a quick app always has (game log, long frames, per-frame record, pipelines), in a run folder under Logs/MacNativeGames/diagnostics (the newest 5 kept). They cost a little speed; leave it off for normal play. Counts from the game's next start.",
                                   "开：正常启动也带上快速版总带的全部诊断（游戏日志、长帧、逐帧记录、管线），记录在 Logs/MacNativeGames/diagnostics 下每局一个目录（留最近 5 个）。会稍微拖慢游戏，平时玩请关着。下次启动游戏时生效。")
    static func memorySaverUnknown(_ word: String) -> String {
        s("memory-saver.txt says \"\(word)\", which the game reads as the default, on", "memory-saver.txt 里写的是“\(word)”，游戏按默认（开）处理")
    }
    static let doneElsewhere = s("Done (started elsewhere; the game is not started from here).", "完成（这个任务是在别处开始的，这里不替它开游戏）。")
    static let workAuto = s("Automatic: MacNativeGames-work beside the apps folder (or the folder an app records)",
                            "自动：App 文件夹旁的 MacNativeGames-work（App 记录了工作目录就用它记录的）")
    static let automatic = s("Automatic", "自动")
    static func kind(_ k: String) -> String {
        switch k {
        case "express": return s("Express update (minutes)", "极速更新（几分钟）")
        case "fast": return s("Fast update (new startup shaders)", "快速更新（重做启动着色器）")
        case "full": return s("Needs a full build with its game files", "要用游戏文件完整打包")
        case "shaders": return s("Updating the shaders and pipelines", "正在更新着色器和管线")
        case "mod-install": return s("Installing the mod", "正在安装模组")
        default: return s("Cannot be updated now", "现在不能更新")
        }
    }

    static func stepTitle(_ n: Int) -> String { zh ? "第\(["一", "二", "三"][n - 1])步" : "Step \(n)" }
    // The build's three pages (user 2026-11-17: "第一步 检查 所有工具 … 第二步 选择 文件 包括key，第三部 打包。 每个步骤 一个页面")
    static let page1 = s("Check this Mac", "检查这台 Mac")
    static let page2 = s("Game files and keys", "游戏文件和密钥")
    static let page3 = s("Build", "打包")
    static let page1Hint = s("What a build needs on this Mac. A red line has a button or a command that fixes it.",
                             "打包需要这台 Mac 具备的东西。红色的一行旁边有修复按钮或命令。")
    static let checking = s("Checking this Mac…", "正在检查这台 Mac…")
    static let next = s("Next", "下一步")
    static let back = s("Back", "上一步")
    static let gameFiles = s("Game files", "游戏文件")
    static let chooseAgain = s("Choose Again…", "重新选择…")
    static let useOpenFonts = s("Use Open-Source Fonts", "用开源字体")
    static let keys = s("Keys", "密钥")
    static let getXcode = s("Get Xcode", "获取 Xcode")
    static let installCLT = s("Install Command Line Tools", "安装命令行工具")
    static let copyCommand = s("Copy Command", "拷贝命令")
    static let metalCommand = "xcodebuild -downloadComponent MetalToolchain"
    static let step1 = s("Choose the game", "选择游戏")
    static let step1Hint = s("Drop the game here, or choose it: an XCI or NSP with its update (a folder that holds them works too), or a Switch 2 dump folder. An NSP also needs your unpacked firmware folder. Nothing is copied.",
                             "把游戏拖到这里，或点“选择…”：XCI 或 NSP 和它的更新（放在一个文件夹里，直接选文件夹也行），或 Switch 2 的游戏文件夹。NSP 还要解开的固件文件夹。文件不会被复制。")
    static let chooseGame = s("Choose Game…", "选择游戏…")
    static let step2 = s("Choose your keys", "选择密钥")
    static let step2Hint = s("The prod.keys dumped from your own Switch. It is remembered for every game.",
                             "从你自己的 Switch 导出的 prod.keys。选一次，以后每个游戏都用它。")
    static let chooseKeys = s("Choose prod.keys…", "选择 prod.keys…")
    static let noKeysNeeded = s("This game needs no keys.", "这个游戏不需要密钥。")
    static let keysOK = s("These keys open the game.", "这份密钥能打开这个游戏。")
    static let step3 = s("Build and play", "打包并游玩")
    static let step3Hint = s("Builds the app (20–40 minutes the first time, much less after), signs it and starts the game.",
                             "打包 App（第一次 20–40 分钟，之后快得多）、签名，然后启动游戏。")
    static let doFirst = s("Do the steps above first.", "先完成上面的步骤。")
    static let macOK = s("This Mac has everything the build needs.", "这台 Mac 已经具备打包需要的一切。")

    static func role(_ r: String) -> String {
        switch r {
        case "keys": return s("Keys", "密钥")
        case "base": return s("Game", "游戏本体")
        case "update": return s("Update", "更新")
        case "dlc": return s("DLC", "DLC")
        case "ns2_dump": return s("Switch 2 game", "Switch 2 游戏")
        case "nup": return s("Game package", "游戏包")
        case "firmware": return s("Firmware", "固件")
        case "fonts": return s("Shared fonts", "系统字体")
        default: return s("Not used", "不用")
        }
    }

    static func stage(_ name: String) -> String {
        switch name {
        case "code": return s("Rewriting the game's code", "改写游戏代码")
        case "data": return s("Extracting the game's data", "解出游戏数据")
        case "update": return s("Merging the update", "合并更新")
        case "shaders": return s("Preparing the shaders", "准备着色器")
        case "app": return s("Assembling and signing the app", "组装并签名 App")
        default: return name
        }
    }

    /// "Stage 2 of 4: Extracting the game's data" (build_app.py's 'i/4' lines; Ocarina of Time and updates have none).
    static func stageOf(_ i: Int, _ n: Int, _ name: String) -> String {
        zh ? "第 \(i) 阶段，共 \(n) 阶段：\(name)" : "Stage \(i) of \(n): \(name)"
    }

    /// "Step 3: Translating the shaders (2 done; 7 steps last time)". A step is a tool the build ran (its log in the work
    /// folder's logs/); the total is this Mac's last build of the same kind, which may skip or add a step this time.
    static func stepLine(_ i: Int, _ last: Int?, _ what: String) -> String {
        let done = i - 1
        if zh {
            var more = done > 0 ? "已完成 \(done) 步" : ""
            if let n = last { more += (more.isEmpty ? "" : "，") + "上次共 \(n) 步" }
            return "现在第 \(i) 步：\(what)" + (more.isEmpty ? "" : "（\(more)）")
        }
        var more = done > 0 ? ["\(done) done"] : []
        if let n = last { more.append("\(n) steps last time") }
        return "Step \(i): \(what)" + (more.isEmpty ? "" : " (\(more.joined(separator: "; ")))")
    }

    /// "400 / 42848 shaders": the running step's own counter.
    static func counted(_ done: Int, _ total: Int, _ unit: String) -> String {
        "\(done) / \(total)" + (unit.isEmpty ? "" : " " + unit)
    }

    /// What a step does, from its log's name (the names build_app.py, update_runtime.py and games/*/build.py give their
    /// logs); an unknown one shows its name.
    static func stepName(_ log: String) -> String {
        let rules: [(String, String, String)] = [   // prefix, English, 中文; the first prefix that matches
            ("native-runtime", "Compiling the game's runtime", "编译游戏运行时"),
            ("runtime-probe", "Checking the runtime", "检查运行时"),
            ("runtime", "Compiling the game's runtime", "编译游戏运行时"),
            ("ns2-corpus", "Collecting the game's shaders", "收集游戏的着色器"),
            ("prepare-shader-seed", "Translating the shaders", "翻译着色器"),
            ("prepare-ns2-seed", "Translating the shaders", "翻译着色器"),
            ("ns2-seed", "Translating the shaders", "翻译着色器"),
            ("compile-shader-libraries", "Compiling the shader libraries", "编译着色器库"),
            ("shader-libs", "Compiling the shader libraries", "编译着色器库"),
            ("shader-list-resolve", "Sorting the warm-up lists", "整理预热清单"),
            ("compute-pipelines", "Building the pipeline archive", "建管线存档"),
            ("mac-pipelines", "Building the pipeline archive", "建管线存档"),
            ("warm-metal-cache", "Warming Metal's cache", "预热 Metal 缓存"),
            ("sign-pipelines", "Signing the pipeline archive", "签名管线存档"),
            ("verify-pipelines", "Checking the pipeline archive", "核对管线存档"),
            ("sign-shaders", "Signing the shader data", "签名着色器数据"),
            ("verify-shaders", "Checking the shader data", "核对着色器数据"),
            ("sign-data", "Signing the game data", "签名游戏数据"),
            ("verify-data", "Checking the game data", "核对游戏数据"),
            ("sign-app", "Signing the app", "签名 App"),
            ("register-app", "Registering the app", "登记 App"),
            ("import-original", "Importing the game files", "导入游戏文件"),
            ("import-adopted", "Importing the game files", "导入游戏文件"),
            ("import_dump", "Importing the game files", "导入游戏文件"),
            ("extract_romfs", "Extracting the game data", "解出游戏数据"),
            ("update-romfs", "Merging the update's data", "合并更新的数据"),
            ("verify-original-modules", "Checking the game's code", "核对游戏代码"),
            ("prepare_modules", "Checking the game's code", "核对游戏代码"),
            ("verify-rewrite", "Checking the rewritten code", "核对改写后的代码"),
            ("rewrite", "Rewriting the game's code", "改写游戏代码"),
            ("prepare_runtime", "Preparing the game's tables", "准备游戏数据表"),
            ("prepare_romfs_backend", "Preparing the game data index", "准备游戏数据索引"),
            ("prepare-shared-fonts", "Preparing the system fonts", "准备系统字体"),
            ("shared_fonts", "Preparing the system fonts", "准备系统字体"),
            ("app-icon", "Making the app icon", "做 App 图标"),
            ("app_icon", "Making the app icon", "做 App 图标"),
            ("python-", "Preparing Python", "准备 Python 环境"),
            ("venv", "Preparing Python", "准备 Python 环境"),
            ("pip", "Preparing Python", "准备 Python 环境"),
            ("sources", "Copying the build scripts", "复制打包脚本"),
            ("fetch-", "Downloading a tool", "下载工具"),
            ("hactool", "Building a tool", "编译工具"),
            ("output_res_overlay", "Making the resolution patch", "做分辨率补丁"),
            ("romfs_patches", "Making the game data patches", "做游戏数据补丁"),
            ("launcher", "Compiling the launcher", "编译启动器"),
        ]
        guard let r = rules.first(where: { log.hasPrefix($0.0) }) else { return log }
        return zh ? r.2 : r.1
    }

    /// What a step's counter counts.
    static func stepUnit(_ log: String) -> String {
        if ["prepare-shader-seed", "prepare-ns2-seed", "ns2-seed", "ns2-corpus"].contains(where: log.hasPrefix) { return s("shaders", "个着色器") }
        if ["compile-shader-libraries", "shader-libs"].contains(where: log.hasPrefix) { return s("shader libraries", "个着色器库") }
        if ["compute-pipelines", "mac-pipelines", "warm-metal-cache"].contains(where: log.hasPrefix) { return s("pipelines", "条管线") }
        return ""
    }

    static func minutes(_ seconds: Double) -> String {
        let m = Int((seconds / 60).rounded(.up))
        return zh ? "约 \(m) 分钟" : "about \(m) min"
    }

    static func clock(_ seconds: Double) -> String {
        let s = Int(seconds)
        return String(format: "%d:%02d", s / 60, s % 60)
    }

    static func left(_ text: String) -> String { zh ? "还剩 \(text)" : "\(text) left" }
    /// The running step's own time left, from its counter's rate (user 2026-11-17: the estimate "没有根据 真实情况来").
    static func stepLeft(_ text: String) -> String { zh ? "这一步还剩\(text)" : "this step: \(text) left" }
    static func elapsed(_ text: String) -> String { zh ? "已用 \(text)" : "\(text) elapsed" }
}
