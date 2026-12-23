import Foundation

/// What `classify` prints (tools/builder_jobs/classify.py report()).
struct ClassifyReport: Codable {
    struct Item: Codable, Identifiable, Hashable {
        var id: String { path }
        let path: String
        let role: String
        let game: String?
        let title: String?
        let version: Int?
        let note: String
    }
    struct Plan: Codable {
        var game: String?
        var app_name: String?
        var base: String?
        var update: String?
        var update_version: Int?
        var dlc: [String]
        var keys: String?
        var firmware: String?
        var fonts: String?
        var games_found: [String]
        var needs_keys: Bool
        var keys_problems: [String]
        var blocks: [String]
        var tool_blocks: [String]?   // the blocks about this Mac's tools (page 3), also in blocks
        var tool_needs: [String]?    // what each one is: "metal" (Xcode's Metal toolchain) or "clt" (the command line tools)
        var notes: [String]
        var font_block: String?   // the block about missing system fonts: 用开源字体 is offered under it
        var open_fonts: Bool?     // the build makes open-source Noto fonts in place of firmware ones (build_job.py)
    }
    let items: [Item]
    let plan: Plan
}

/// What `checks` prints (tools/builder_jobs/checks.py).
struct ChecksReport: Codable {
    struct Check: Codable, Identifiable {
        let id: String
        let ok: Bool
        let text: String
        let fix: String?
        let action: String?
    }
    let checks: [Check]
}

/// What `apps` prints (tools/builder_jobs/installed.py): the game apps on this Mac and the update each needs.
struct InstalledReport: Codable {
    struct App: Codable, Identifiable, Equatable {
        var id: String { app }
        let app: String
        let name: String
        let game: String?
        let version: String?
        let kind: String        // express, fast, full or error (update_runtime.py --plan)
        let reason: String
        let work: String?
        let commit: String?
        let current: Bool?      // the newest code makes the same app of it: an express / fast update brings nothing new
        let shaders: String?    // "title": a quick app (only the title's shaders), offered 补全着色器
    }
    let apps: [App]
}

/// The request `build` reads (tools/builder_jobs/build_job.py command()): dropped files (plan, into app when that game
/// is installed), or an installed app to update (update) without files.
struct BuildRequest: Codable {
    var plan: ClassifyReport.Plan? = nil
    var output_dir: String? = nil
    var work_root: String? = nil
    var platform: String? = nil
    var app: String? = nil
    var update: String? = nil
    var work: String? = nil       // with update: a work folder moved on the Storage page, which the app records from then on
    var shaders: Bool? = nil      // with update: only its shaders and pipelines, from the game's newest list (shader_update.py)
    var quick: Bool? = nil        // 快速启动: only the title's shaders (Ocarina of Time; build_job.job_env OOT_SHADERS=title)
    var install: String? = nil    // with app: a mod installed by a job of its own ("character-select": character_select.py)
}

/// One line `build` prints (tools/builder_jobs/events.py); fields a kind does not have are nil.
struct BuildEvent: Decodable {
    let event: String
    let t: Double?
    // plan
    let game: String?, app: String?, work: String?, log: String?, measured: Bool?, kind: String?, steps_last: Int?
    // stage / step
    let index: Int?, total: Int?, name: String?, text: String?
    // progress
    let fraction: Double?, left: Double?, elapsed: Double?, step_done: Int?, step_total: Int?, step_left: Double?
    // code: the job gets the newest code first (launcher/code_updates.py); done and total (above) are bytes
    let state: String?, done: Int?, number: Int?
    // done; new: a `code` job brought newer code
    let ok: Bool?, cancelled: Bool?, message: String?, detail: String?, step_log: String?, note: String?, new: Bool?
    let reported: Bool?   // the error log went to the site (tools/builder_jobs/build_errors.py; BuildErrors)
}
