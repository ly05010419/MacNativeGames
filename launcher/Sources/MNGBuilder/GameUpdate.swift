import SwiftUI

extension GameRevision {
    static func fetch<V: Decodable>(_ path: String) async throws -> V {
        let url = URL(string: "https://api.github.com/repos/\(repository)/\(path)")!
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 18)
        request.setValue("MNG-Launcher", forHTTPHeaderField: "User-Agent")
        let (data, response) = try await URLSession.shared.data(for: request)
        guard let http = response as? HTTPURLResponse, http.statusCode == 200 else {
            let code = (response as? HTTPURLResponse)?.statusCode ?? 0
            throw NSError(domain: "GitHub", code: code, userInfo: [NSLocalizedDescriptionKey: "GitHub HTTP \(code)"])
        }
        return try JSONDecoder().decode(V.self, from: data)
    }

    // Portable builds carry immutable source. A developer's checkout may have moved since packaging.
    static func target() async -> String {
        if Paths.isRelease { return Bundle.main.infoDictionary?["MNGSourceCommit"] as? String ?? "" }
        guard let repo = Paths.repo else { return "" }
        return await Task.detached {
            let marker = repo.appendingPathComponent(".mng-source-commit")
            if let value = try? String(contentsOf: marker, encoding: .utf8) {
                return value.trimmingCharacters(in: .whitespacesAndNewlines)
            }
            let git = Process(), pipe = Pipe()
            git.executableURL = URL(fileURLWithPath: "/usr/bin/git")
            git.arguments = ["-C", repo.path, "rev-parse", "HEAD"]
            git.standardOutput = pipe
            do { try git.run() } catch { return "" }
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            git.waitUntilExit()
            return git.terminationStatus == 0 ? String(decoding: data, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines) : ""
        }.value
    }
}

struct UpdatePreview {
    let app: InstalledReport.App
    let latest: String
    let changes: GameRevision.Comparison
}

struct GameUpdateButton: View {
    let app: InstalledReport.App
    let width: CGFloat
    @EnvironmentObject var model: Model
    @State private var checking = false
    @State private var result = ""
    @State private var reason = ""

    var body: some View {
        Button { checking = true } label: {
            Text(checking ? T.s("Checking…", "正在检查…") :
                    result.isEmpty ? T.s("Check for updates", "检查更新") : result)
                .frame(maxWidth: width)
        }
        .buttonStyle(.bordered)
        .disabled(checking)
        .help(reason.isEmpty ? T.s("Check for updates", "检查更新") : reason)
        .task(id: checking) {
            guard checking else { return }
            defer { checking = false }
            reason = ""
            result = ""
            guard let installed = app.commit, GameRevision.valid(installed) else {
                result = T.s("Unknown build", "缺少构建版本")
                return
            }
            do {
                let head: GameRevision.Revision = try await GameRevision.fetch("commits/main")
                try Task.checkCancellation()
                guard GameRevision.valid(head.sha) else { throw URLError(.badServerResponse) }
                if GameRevision.same(installed, head.sha) {
                    result = T.s("Up to date", "已是最新版本")
                    return
                }
                let changes: GameRevision.Comparison = try await GameRevision.fetch("compare/\(installed)...\(head.sha)")
                try Task.checkCancellation()
                switch changes.status {
                case "ahead":
                    guard model.installed.contains(app), model.updatePreview == nil else { return }
                    model.updatePreview = UpdatePreview(app: app, latest: head.sha, changes: changes)
                case "identical": result = T.s("Up to date", "已是最新版本")
                case "behind": result = T.s("Ahead of upstream", "当前版本领先上游")
                case "diverged": result = T.s("Different branch", "与上游分支不同")
                default: throw URLError(.badServerResponse)
                }
            } catch {
                guard !Task.isCancelled else { return }
                result = T.s("Check failed · Retry", "检查失败，点击重试")
                reason = error.localizedDescription
            }
        }
    }
}

struct GameUpdatePanel: View {
    @EnvironmentObject var model: Model
    @FocusState private var focused: Bool
    private func dismiss() { model.updatePreview = nil }
    let preview: UpdatePreview
    private var app: InstalledReport.App { preview.app }
    private var latest: String { preview.latest }
    private var changes: GameRevision.Comparison { preview.changes }
    @State private var target = ""
    @State private var available: GameRevision.Comparison?
    @State private var busy = true
    @State private var failure = ""
    @State private var attempt = 0
    @State private var confirming = false
    private var installed: String { app.commit ?? "" }
    private var canInstall: Bool {
        available?.status == "ahead" && !busy && failure.isEmpty
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text(app.name).font(.title2.bold())
            Grid(alignment: .leading, horizontalSpacing: 20) {
                version(T.s("Installed", "已安装"), installed)
                version(T.s("Upstream main", "上游最新版"), latest)
                version(T.s("Launcher source", "安装器可用版本"), target)
            }
            if busy {
                ProgressView(T.s("Checking GitHub…", "正在查询 GitHub…")).controlSize(.small)
            } else {
                if !failure.isEmpty { Text(failure).foregroundStyle(.orange) }
                if !GameRevision.same(latest, target) && !latest.isEmpty {
                    Text(T.s("For the latest build, update the Launcher or its source first.",
                             "要安装上游最新版，请先更新安装器或本地源码。")).foregroundStyle(.secondary)
                }
                ScrollView {
                    VStack(alignment: .leading, spacing: 10) {
                        if let available, available.status == "ahead", !GameRevision.same(target, latest) {
                            history(available, target)
                        }
                        history(changes, latest)
                    }.frame(maxWidth: .infinity, alignment: .leading)
                }.frame(height: 225)
            }
            Divider()
            HStack {
                if !failure.isEmpty { Button(T.s("Retry", "重试")) { attempt += 1 } }
                Spacer()
                Button(action: dismiss) {
                    Text(canInstall ? T.s("Cancel", "取消") : T.s("Close", "关闭"))
                        .frame(minWidth: 72, minHeight: 24).contentShape(Rectangle())
                }
                .buttonStyle(.bordered).controlSize(.large)
                .keyboardShortcut(.cancelAction)
                if canInstall {
                    Button(T.s("Update to ", "更新到 ") + target.prefix(8)) {
                        confirming = true
                    }.buttonStyle(.borderedProminent).disabled(model.phase == .building || model.phase == .cancelling || confirming)
                }
            }
        }
        .padding(24).frame(width: 580)
        .background(Color(nsColor: .windowBackgroundColor), in: RoundedRectangle(cornerRadius: 16))
        .overlay { RoundedRectangle(cornerRadius: 16).strokeBorder(.secondary.opacity(0.4)).allowsHitTesting(false) }
        .shadow(color: .black.opacity(0.22), radius: 12, y: 4)
        .contentShape(Rectangle())
        .focusable().focused($focused).focusEffectDisabled()
        .onAppear { focused = true }
        .onExitCommand { dismiss() }
        .task(id: attempt) { await check() }
        .task(id: confirming) {
            guard confirming else { return }
            busy = true
            let actual = await GameRevision.target()
            guard !Task.isCancelled, model.updatePreview?.app == app else { return }
            guard actual == target, model.installed.contains(app) else {
                failure = T.s("Build changed. Reopen this window.", "版本已变化，请重新打开检查窗口。")
                busy = false
                confirming = false
                return
            }
            dismiss()
            model.update(app)
        }
    }

    private func version(_ label: String, _ hash: String) -> some View {
        GridRow {
            Text(label).foregroundStyle(.secondary)
            Text(GameRevision.valid(hash) ? String(hash.prefix(8)) : "—").monospaced().textSelection(.enabled)
        }
    }

    private func history(_ result: GameRevision.Comparison, _ hash: String) -> some View {
        VStack(alignment: .leading, spacing: 7) {
            Link(T.s("Repository changes", "仓库变更") + " · \(installed.prefix(8)) → \(hash.prefix(8)) (\(result.total_commits))",
                 destination: URL(string: "https://github.com/\(GameRevision.repository)/compare/\(installed)...\(hash)")!)
            Text(result.summary(for: app.game ?? "")).foregroundStyle(.secondary).font(.callout)
            ForEach(result.commits.suffix(30).reversed(), id: \.sha) { revision in
                Text(verbatim: "\(revision.sha.prefix(8))  \(revision.title)").font(.callout).textSelection(.enabled)
            }
            if result.total_commits > 30 {
                Text(T.s("Latest 30 shown. Open the link for all changes.", "仅展示最近 30 条，点击上方链接查看全部。")).font(.caption)
            }
        }
    }

    private func check() async {
        busy = true
        failure = ""
        available = nil
        defer { busy = false }
        target = await GameRevision.target()
        do {
            if GameRevision.same(target, latest) {
                available = changes
            } else if GameRevision.valid(target), !GameRevision.same(target, installed) {
                available = try await GameRevision.fetch("compare/\(installed)...\(target)")
            }
        } catch {
            failure = T.s("Could not verify versions. ", "无法核实版本。") + error.localizedDescription
        }
    }
}
