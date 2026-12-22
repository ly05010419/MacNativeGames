import AppKit
import SwiftUI

/// New code without a new MNG Launcher (user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用，除非launcher有更新 才更新
/// launcher"). The window holds no rule: bundled_job.py and code_updates.py, in the app's Resources, look for it, get it
/// before every build and update, check its signature and choose what every job runs with. The window
///   - asks what is out at the start and every ten minutes (`news`), so the games it would change have a blue update button;
///   - shows how far a job is with getting it (ActionSection), and what it brings (WhatsNewSheet);
///   - gets it when the Build page opens (`code`): what reads the player's files must know the versions the newest code
///     builds, or a first build would be refused by the older code;
///   - takes one dropped on it as a file (`code <file>`), for a network that does not reach the addresses.
enum CodeUpdate {
    enum Phase: Equatable { case idle, working(CodeNews.Step?), done(String), failed(String) }

    static let every: TimeInterval = 600
    static let state = Paths.support.appendingPathComponent("sources/code-check.json")
}

extension Model {
    func startLookingForNews() {
        guard Paths.bundledJob != nil else { return }   // a Launcher built from a checkout runs the checkout's code
        Task { await lookForNews() }
        Timer.scheduledTimer(withTimeInterval: CodeUpdate.every, repeats: true) { [weak self] _ in
            Task { @MainActor in await self?.lookForNews() }
        }
    }

    /// The newest Launcher and the newest code; the games are looked at again when there is other code than before.
    func lookForNews() async {
        guard let data = try? await Job.collect(["news"]), let found = try? JSONDecoder().decode(CodeNews.Numbers.self, from: data) else { return }
        let known = codeNumbers.code
        readNews()
        codeNumbers = found
        if !jobRunning, found.code != known, found.newer || known != nil { await loadInstalled() }   // a job's end looks too
        if page == "build" { getNewestCode() }
    }

    /// What the last look left for the window, in the two files the jobs write.
    func readNews() {
        newerLauncher = Self.newerLauncher(than: Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "")
        guard Paths.bundledJob != nil, let carried = Bundle.main.object(forInfoDictionaryKey: "MNGSourceArchiveSHA256") as? String,
              let news = CodeNews.read(try? Data(contentsOf: CodeUpdate.state), carried: carried) else { return }
        codeUpdates = news.updates
        if let code = news.code { codeNumbers.code = code }
    }

    /// The Build page is open and newer code is out: it is got now, and the files are read again with it.
    func getNewestCode() {
        if codeNumbers.newer, !busy, codeJob == nil { getCode(nil) }
    }

    /// The files that are a game's; a code update among them is taken as what it is.
    func withoutCode(_ urls: [URL]) -> [URL] {
        if let package = urls.last(where: CodeNews.isPackage) { getCode(package) }
        return urls.filter { !CodeNews.isPackage($0) }
    }

    /// The newest code, or the code in a file: in use for every job after this one.
    func getCode(_ package: URL?) {
        guard Paths.bundledJob != nil else {
            if package != nil { codeUpdate = .failed(T.codeOfCheckout) }
            return
        }
        guard !launcherUpdateRunning else {   // it would run the Python of an app about to be replaced
            if package != nil { codeUpdate = .failed(T.codeWhileUpdating) }
            return
        }
        guard codeJob == nil else { codeNext = package ?? codeNext; return }
        codeUpdate = .working(nil)
        do {
            codeJob = try Job(["code"] + (package.map { [$0.path] } ?? []),
                              onLine: { [weak self] line in self?.codeLine(line, dropped: package != nil) },
                              ended: { [weak self] _ in self?.codeEnded() })
        } catch {
            codeUpdate = .failed(error.localizedDescription)
        }
    }

    private func codeLine(_ line: String, dropped: Bool) {
        guard let data = line.data(using: .utf8), let e = try? JSONDecoder().decode(BuildEvent.self, from: data) else { return }
        switch e.event {
        case "code":
            codeUpdate = .working(CodeNews.Step(state: e.state, done: e.done, total: e.total))
        case "done" where e.ok == true:
            if let number = e.number { codeNumbers = CodeNews.Numbers(code: max(number, codeNumbers.code ?? 0), here: number) }
            if e.new == true { Task { await runChecks(); await loadInstalled(); await classify() } }   // asked again of the new code
            guard dropped else { codeUpdate = .idle; return }
            let said = CodeUpdate.Phase.done(e.new == true ? T.codeTaken : T.codeNotNewer)
            codeUpdate = said
            DispatchQueue.main.asyncAfter(deadline: .now() + 10) { [weak self] in
                if self?.codeUpdate == said { self?.codeUpdate = .idle }
            }
        case "done":
            codeUpdate = .failed(e.message ?? T.codeFailed)
        default:
            break
        }
    }

    private func codeEnded() {
        codeJob = nil
        if case .working = codeUpdate { codeUpdate = .failed(T.codeFailed) }   // it ended without saying why
        if let next = codeNext { codeNext = nil; getCode(next) }
    }
}

/// A job before its work: how far it is with the newest code (ActionSection, in place of the build's steps).
struct CodeStepLine: View {
    let step: CodeNews.Step

    var body: some View {
        Text(T.codeStep(step)).font(.title3.monospacedDigit())
        if let part = step.part { ProgressView(value: part).frame(maxWidth: 360) }
    }
}

/// Code taken outside a build (a dropped file, the Build page), at the window's bottom right beside the Launcher's own
/// update (LauncherUpdateProgress). A failure stays until it is closed.
struct CodeUpdateProgress: View {
    @EnvironmentObject var model: Model

    var body: some View {
        switch model.codeUpdate {
        case .idle:
            EmptyView()
        case .working(let step):
            box {
                if let part = step?.part { ProgressView(value: part).frame(width: 90) } else { ProgressView().controlSize(.small) }
                Text(T.codeStep(step)).monospacedDigit().foregroundStyle(.secondary)
            }
        case .done(let text):
            box {
                Label(text, systemImage: "checkmark.circle.fill").foregroundStyle(.green)
                close
            }
        case .failed(let text):
            box {
                Label(text, systemImage: "exclamationmark.triangle.fill").foregroundStyle(.orange).textSelection(.enabled)
                close
            }
        }
    }

    private var close: some View {
        Button { model.codeUpdate = .idle } label: { Image(systemName: "xmark.circle.fill") }
            .buttonStyle(.plain).foregroundStyle(.secondary).accessibilityIdentifier("code-update-close")
    }

    private func box(@ViewBuilder _ content: () -> some View) -> some View {
        HStack(spacing: 8, content: content)
            .font(.callout)
            .fixedSize(horizontal: false, vertical: true)
            .padding(.horizontal, 12).padding(.vertical, 7)
            .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 15))
            .frame(maxWidth: 460, alignment: .trailing)
            .accessibilityIdentifier("code-update")
    }
}

/// A code update dropped anywhere on the window. Any other file is not for this: the Build page's areas take the game's.
struct CodeFileDrop: DropDelegate {
    let take: (URL) -> Void

    private var file: URL? {
        (NSPasteboard(name: .drag).readObjects(forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true]) as? [URL])?
            .last(where: CodeNews.isPackage)
    }

    func validateDrop(info: DropInfo) -> Bool { file != nil }

    func performDrop(info: DropInfo) -> Bool {
        guard let file else { return false }
        take(file)
        return true
    }
}
