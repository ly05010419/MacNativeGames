import AppKit
import SwiftUI

/// The program's start: an add-on's command-line step (CoverAddOn.commandLine) runs and exits before AppKit starts (in
/// the App's init it never ran: NSApplicationMain waited for events first); anything else is the window.
@main
enum Launcher {
    static func main() {
        MetalHud.stayOff()   // before anything uses Metal
        coverAddOn?.commandLine()
        BuilderApp.main()
    }
}

struct BuilderApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    @StateObject private var model = Model()

    var body: some Scene {
        Window(Self.windowTitle(code: nil), id: "main") {
            ContentView()
                .navigationTitle(Self.windowTitle(code: model.codeNumbers.here))   // follows the code in use
                .frame(minWidth: 640, minHeight: 620)
                // where the version label was: the 新功能 / 这次更新 button (WhatsNew.swift), the Launcher's own update in
                // progress left of it (LauncherUpdate.swift), and new code got outside a build (CodeUpdate.swift)
                .overlay(alignment: .bottomTrailing) {
                    HStack(spacing: 0) { CodeUpdateProgress(); LauncherUpdateProgress(); WhatsNewButton() }
                }
                .onDrop(of: [.fileURL], delegate: CodeFileDrop { model.getCode($0) })   // a code update (CodeUpdate.swift)
                .environmentObject(model)
        }
        // the size it opens at the first time (user 2026-12-04, a screenshot of the window as they had it: "launcher 默认大小
        // 这么大"; its saved frame was 1280 x 1086 points); measured: the window opens at exactly this frame, title bar
        // included (1280 x 1058 gave a 1058-point frame). macOS keeps the size a player sets after that
        .defaultSize(width: 1280, height: 1086)
        .windowResizability(.contentMinSize)
        Settings { UsageStatsSettings() }   // MNG Launcher > Settings… (UsageStats.swift)
    }

    /// The window's title with the Launcher's version, "MNG Launcher - 1.1.2" (user 2026-11-21: "version信息 放在 窗口
    /// title 上"; until then a label at the window's bottom right, 2026-11-17), from its Info.plist (make_app.py: the
    /// release's --version). Only a release has a version ("版本号 不对？？？" — a Launcher built from a checkout said
    /// 1.0.0): one built here names its bundled code's commit instead.
    static func windowTitle(code: Int?) -> String {
        let info = Bundle.main.infoDictionary ?? [:]
        return T.windowTitle(release: Paths.isRelease, version: info["CFBundleShortVersionString"] as? String ?? "?",
                             commit: (info["MNGSourceCommit"] as? String).map { String($0.prefix(8)) } ?? "?", code: code)
    }
}

extension Notification.Name {
    static let mngOpenFiles = Notification.Name("MNGOpenFiles")
}

final class Delegate: NSObject, NSApplicationDelegate {
    /// Files opened before the window's model exists (open -a "MNG Launcher" <files> starts the app with them).
    static var pending: [URL] = []

    func application(_ application: NSApplication, open urls: [URL]) {
        Delegate.pending += urls
        NotificationCenter.default.post(name: .mngOpenFiles, object: urls)
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        // dark always, whatever the Mac's own setting (user 2026-11-19: "默认 改成 黑色背景 不用 白色背景"): the window,
        // Settings and the alerts alike
        NSApp.appearance = NSAppearance(named: .darkAqua)
        NSApp.setActivationPolicy(.regular)   // a bare executable (swift run) gets a Dock icon and focus too
        NSApp.activate(ignoringOtherApps: true)
        UsageStats.start()   // the day's report of active players, unless turned off (UsageStats.swift)
        ErrorReports.start()   // build errors and game crashes to the site, at the start and every ten minutes (UsageStats.swift)
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}
