import AppKit
import SwiftUI

/// What's new (user 2026-11-21: "launcher 里 添加一个新按钮 叫做 what's new，点击 显示 这版 都有什么更新", Mac only): a
/// button at the window's bottom right, where the version label was (the version is in the window's title now), opening
/// a sheet with update notes. The notes are a file each version must commit (mac/Resources/whats-new.json, checked by
/// make_app.py, published beside the release's disk image; "新版本 必须提交一个 更新说明文件"). When a newer Launcher is
/// out the sheet shows its notes and 更新 beside 取消 ("当我们有新版本 就显示 更新按钮 … 这个弹出 就变成 新版本里的 更新说明
/// 文件 内容"); otherwise this version's own, with 取消 only, under those of the code published since (CodeUpdate.swift).
enum WhatsNew {
    struct Item: Equatable { let en: String; let zh: String }

    /// This version's notes, from the file the app carries; none in a build without it.
    static let carried: [Item] = {
        guard let url = Bundle.main.url(forResource: "whats-new", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let file = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let items = file["items"] as? [[String: String]] else { return [] }
        return items.compactMap { item in item["zh"].flatMap { zh in item["en"].map { Item(en: $0, zh: zh) } } }
    }()

    /// The version whose What's New opens by itself at its first start: a release's (user 2026-11-21: "每个新版本 第一次
    /// 启动 自动 打开 下次就不要了"); nil for a Launcher built from a checkout, which has no version and changes with
    /// every build (the button still opens it; MNG_TEST_WHATS_NEW=1 opens it at the start).
    static var releaseVersion: String? {
        Paths.isRelease ? Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String : nil
    }

    /// A newer Launcher is out (Model.newerLauncher): the button says 新功能 and the sheet shows its notes with 更新;
    /// else 这次更新 and this version's notes. The sheet's 更新 is the only way to the update now (the top right's
    /// button went, 2026-11-21), so whatever offered that button offers it here too (Model.launcherUpdateOffer: the
    /// release tests' MNG_LAUNCHER_UPDATE_TEST, or a failed update to try again), this version's notes standing in.
    /// An update under way is one to a newer Launcher, whatever started it: the button then says 新功能, never
    /// 这次更新 beside the progress (user 2026-11-21: "这对吗？" over "正在下载 42%" next to 这次更新).
    /// TEST BUILD ONLY: MNG_TEST_WHATS_NEW=update or =progress acts as if a newer one were out.
    @MainActor static func newer(_ model: Model) -> (version: String, url: URL, notes: [Item])? {
        if !Paths.isRelease, ["update", "progress"].contains(ProcessInfo.processInfo.environment["MNG_TEST_WHATS_NEW"]) {
            return ("0.0.0", URL(string: "https://github.com/")!, carried)
        }
        if let newer = model.newerLauncher { return newer }
        if model.launcherUpdateOffer != nil || model.launcherUpdateRunning {
            return ("", URL(string: "https://github.com/")!, carried)
        }
        return nil
    }

    /// Opens by itself when this version's list was not shown yet: a new version, or the first start ever.
    static func opensByItself(seen: String, version: String?) -> Bool {
        guard let version else { return false }
        return seen != version
    }
}

struct WhatsNewButton: View {
    @EnvironmentObject var model: Model
    @State private var shown = false
    /// The last version whose What's New opened by itself (UserDefaults: once per version, not on every start).
    @AppStorage("whatsNewSeen") private var seen = ""

    var body: some View {
        // green and larger (user 2026-11-21: "按钮 用绿色 大一点"; at first a small grey capsule like the version label)
        Button { shown = true } label: {
            // 新功能 with a newer Launcher out, else 这次更新, as the sheet's title (user 2026-11-21: "这里也不叫 新功能"
            // without a newer version, "叫 这次更新")
            Label(WhatsNew.newer(model) != nil ? T.whatsNew : T.thisUpdate, systemImage: "sparkles")
                .font(.body.weight(.semibold))
                .foregroundStyle(.white)
                .padding(.horizontal, 16).padding(.vertical, 9)
                .background(Color.green, in: Capsule())
                .shadow(color: .black.opacity(0.3), radius: 6, y: 2)
                .contentShape(Capsule())
        }
        .buttonStyle(.plain)
        .padding(12)
        .help(T.whatsNewHelp)
        .accessibilityIdentifier("whats-new")
        .sheet(isPresented: $shown) { WhatsNewSheet().environmentObject(model) }
        .task {
            // TEST BUILD ONLY: MNG_TEST_WHATS_NEW=progress shows the update's progress at the bottom right, held at 42%,
            // to see where it sits without a release to update to
            if !Paths.isRelease, ProcessInfo.processInfo.environment["MNG_TEST_WHATS_NEW"] == "progress" {
                model.launcherUpdate = .downloading(0.42)
                return
            }
            let version = WhatsNew.releaseVersion
            // TEST BUILD ONLY: MNG_TEST_WHATS_NEW=1 opens it at the start, for a screenshot without a click
            let test = !Paths.isRelease && ["1", "update"].contains(ProcessInfo.processInfo.environment["MNG_TEST_WHATS_NEW"])
            guard WhatsNew.opensByItself(seen: seen, version: version) || test else { return }
            // once the window is on screen (a sheet needs its window; after an update the new Launcher is opened by a
            // script the moment it is in place), at most 10 s, then a second more
            for _ in 0..<40 where !NSApp.windows.contains(where: { $0.isVisible }) {
                try? await Task.sleep(for: .milliseconds(250))
            }
            try? await Task.sleep(for: .seconds(1))
            shown = true   // seen is recorded by the sheet when it appears (WhatsNewSheet), not here
        }
    }
}

struct WhatsNewSheet: View {
    @EnvironmentObject var model: Model
    @Environment(\.dismiss) private var dismiss
    /// This version's list counts as seen only when the sheet is on screen (user 2026-11-21 chose "2": 1.1.2's first
    /// start after the update showed no sheet once though it was recorded as seen; asked for, not shown, it opens again)
    @AppStorage("whatsNewSeen") private var seen = ""

    private var newer: (version: String, url: URL, notes: [WhatsNew.Item])? { WhatsNew.newer(model) }
    private var items: [WhatsNew.Item] { newer.map(\.notes) ?? WhatsNew.carried }
    private var code: [CodeNews.Update] { newer == nil ? model.codeUpdates : [] }

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack(spacing: 10) {
                Image(systemName: "sparkles").font(.title2).foregroundStyle(.yellow)
                // "如果 有更新按钮 显示就是 新功能，如果没有 显示 这次更新" (user 2026-11-21)
                Text(newer != nil ? T.whatsNew : T.thisUpdate).font(.title2.weight(.bold))
                Spacer()   // no name or version beside it (user 2026-11-21: "去掉 游戏安装器 和 版本号": the title has them)
            }
            if code.reduce(items.count, { $0 + $1.items.count + 1 }) > 14 {   // more than a sheet's height
                ScrollView { notes.frame(maxWidth: .infinity, alignment: .leading) }.frame(height: 440)
            } else {
                notes
            }
            // with a newer Launcher: 取消 on the left, 更新 on the right ("更新放右边， 取消 放左边"); without: 取消 alone, on
            // the right ("只有一个取消 按钮， 放右边 就行"); both wider than their words ("按键 长一点")
            HStack {
                if newer != nil {
                    cancel
                    Spacer()
                    Button {
                        model.updateLauncher()   // the update button's own path (LauncherUpdate.swift)
                        dismiss()
                    } label: { Text(T.whatsNewUpdate).frame(minWidth: 72) }
                        .controlSize(.large).buttonStyle(.borderedProminent).keyboardShortcut(.defaultAction)
                        .disabled(model.launcherUpdateBlocked || model.launcherUpdateRunning)
                        .help(model.launcherUpdateBlocked ? T.updateBlocked : T.updateHelp)
                } else {
                    Spacer()
                    cancel
                }
            }
        }
        .padding(24)
        .frame(width: 460)
        .onAppear { if let version = WhatsNew.releaseVersion { seen = version } }   // shown: not again at the next start
    }

    private var notes: some View {
        VStack(alignment: .leading, spacing: 16) {
            ForEach(code, id: \.number) { update in
                Text(T.codeUpdateOf(update.day)).font(.headline)
                list(update.items.map { WhatsNew.Item(en: $0.en, zh: $0.zh) })
            }
            if !code.isEmpty {
                if model.codeNumbers.newer { Text(T.codeHow).font(.callout).foregroundStyle(.secondary) }
                Text("\(T.windowName) \(WhatsNew.releaseVersion ?? "")").font(.headline)
            }
            if items.isEmpty {   // a newer release that published no notes
                Text(T.whatsNewNoNotes).font(.body).foregroundStyle(.secondary)
            }
            list(items)
        }
    }

    private func list(_ items: [WhatsNew.Item]) -> some View {
        ForEach(Array(items.enumerated()), id: \.offset) { i, item in
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Text("\(i + 1).").font(.body.monospacedDigit().weight(.semibold)).foregroundStyle(.secondary)
                Text(T.s(item.en, item.zh)).font(.body).fixedSize(horizontal: false, vertical: true)
            }
        }
    }

    private var cancel: some View {
        Button { dismiss() } label: { Text(T.whatsNewClose).frame(minWidth: 72) }
            .controlSize(.large).keyboardShortcut(.cancelAction)
    }
}
