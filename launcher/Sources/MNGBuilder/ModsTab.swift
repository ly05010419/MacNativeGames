import AppKit
import SwiftUI
import UniformTypeIdentifiers

private enum ModsText {
    static let up = T.s("Move up", "上移")
    static let down = T.s("Move down", "下移")
    static let cancel = T.s("Cancel", "取消")
}

/// The player's own mods (tab_mods.py over tools/builder's mod models): add a folder or an archive, switch on, order,
/// remove, Apply, the player's own backups. Every text of the old window's Mods tab comes from Python, in the Mac's
/// language; the page holds no rule.
struct ModsPage: View {
    let app: String
    @EnvironmentObject var model: Model
    @State private var state: ModsState?
    @State private var error: String?
    @State private var changed = ""         // a quick read after a change keeps the last full check's line
    @State private var status = ""
    @State private var statusOK = true
    @State private var busy = false
    @State private var removing: ModsState.Mod?
    @State private var clearingBackups = false

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            if let error { Label(error, systemImage: "xmark.octagon").foregroundStyle(.red).textSelection(.enabled) }
            if let s = state {
                Text("\(s.name) · \(s.version)").font(.headline)
                if !s.reason.isEmpty {
                    Text(s.reason).foregroundStyle(.secondary)
                } else {
                    content(s)
                }
            } else if error == nil {
                ProgressView()
            }
        }
        .task { await load() }
        .onChange(of: model.phase) { _, phase in   // an install from this page ended: the page shows the mod now
            if phase == .done || phase == .failed { Task { await load() } }
        }
        .confirmationDialog(removing?.confirm_remove ?? "", isPresented: Binding(get: { removing != nil },
                                                                                set: { if !$0 { removing = nil } })) {
            Button(state?.word(.remove) ?? "", role: .destructive) {
                if let m = removing { change(Ask.removeMod(app, m.id)) }
                removing = nil
            }
            Button(ModsText.cancel, role: .cancel) { removing = nil }
        }
        .confirmationDialog(state?.backups?.confirm ?? "", isPresented: $clearingBackups) {
            Button(state?.word(.remove_backups) ?? "", role: .destructive) {
                if let names = state?.backups?.names { change(Ask.removeModBackups(app, names)) }
            }
            Button(ModsText.cancel, role: .cancel) {}
        }
    }

    @ViewBuilder private func content(_ s: ModsState) -> some View {
        if let o = s.offer {
            GroupBox {
                VStack(alignment: .leading, spacing: 6) {
                    Text(o.title).font(.subheadline.weight(.semibold))
                    Text(o.text).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                    Button(o.button) { model.install(o.install, app: app) }
                        .buttonStyle(.borderedProminent).disabled(busy || model.jobRunning)
                }
                .frame(maxWidth: .infinity, alignment: .leading).padding(4)
            }
        }
        Text(s.note).font(.callout).foregroundStyle(.secondary)
        HStack {
            Button(s.word(.add)) { pick(archive: false) }
            Button(s.word(.add_archive)) { pick(archive: true) }
        }
        .disabled(busy)
        ForEach([changed, s.code_pending, s.not_applied, s.switched_off].filter { !$0.isEmpty }, id: \.self) { line in
            Label(line, systemImage: "exclamationmark.triangle").foregroundStyle(.red)
        }
        if !s.code_line.isEmpty { Label(s.code_line, systemImage: "info.circle").font(.callout).foregroundStyle(.secondary) }
        if s.mods.isEmpty { Text(s.empty).foregroundStyle(.secondary) }
        ForEach(Array(s.mods.enumerated()), id: \.element.id) { index, mod in
            row(mod, first: index == 0, last: index == s.mods.count - 1, in: s)
        }
        if let b = s.backups {
            HStack {
                Text(b.text).font(.caption).foregroundStyle(.secondary)
                Spacer()
                Button(s.word(.remove_backups)) { clearingBackups = true }.disabled(busy)
            }
        }
        Divider()
        HStack(alignment: .top) {
            if !status.isEmpty {
                Text(status).foregroundStyle(statusOK ? Color.green : Color.red).textSelection(.enabled)
            }
            Spacer()
            Button(s.word(.apply)) { apply() }.buttonStyle(.borderedProminent).disabled(busy)
        }
    }

    private func row(_ mod: ModsState.Mod, first: Bool, last: Bool, in s: ModsState) -> some View {
        GroupBox {
            VStack(alignment: .leading, spacing: 4) {
                HStack {
                    Toggle(mod.name, isOn: Binding(get: { mod.enabled }, set: { change(Ask.enableMod(app, mod.id, $0)) }))
                        .toggleStyle(.switch).font(.headline).disabled(busy || !mod.valid)
                    Spacer()
                    Button(s.word(.remove)) { removing = mod }.disabled(busy)
                    Button { change(Ask.moveMod(app, mod.id, by: -1)) } label: { Image(systemName: "chevron.up") }
                        .help(ModsText.up).disabled(busy || first)
                    Button { change(Ask.moveMod(app, mod.id, by: 1)) } label: { Image(systemName: "chevron.down") }
                        .help(ModsText.down).disabled(busy || last)
                }
                if let code = mod.code {
                    Toggle(s.word(.code_toggle), isOn: Binding(get: { code }, set: { change(Ask.includeModCode(app, mod.id, $0)) }))
                        .toggleStyle(.switch).font(.caption).disabled(busy).padding(.leading, 16)
                }
                ForEach(mod.details, id: \.self) { d in
                    Text(d).font(.caption).foregroundStyle(mod.bad ? Color.red : Color.secondary).textSelection(.enabled)
                        .padding(.leading, 16)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    private func show(_ s: ModsState) {
        if s.checked { changed = s.changed }
        state = s
        error = nil
    }

    /// The full read (import, checks again): on opening the page; Apply answers with one too.
    private func load() async {
        do { show(try await Ask.mods(app).answer()) }
        catch { self.error = error.localizedDescription }
    }

    /// One change; the answer is the new state (a quick read, as the old tab did after a toggle or a move).
    private func change(_ question: Question<ModsState>) {
        guard !busy else { return }
        busy = true
        Task {
            do { show(try await question.answer()) }
            catch { status = error.localizedDescription; statusOK = false }
            busy = false
        }
    }

    private func pick(archive: Bool) {
        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = !archive
        panel.canChooseFiles = archive
        if archive {
            panel.allowedContentTypes = (state?.archives ?? ["zip"]).compactMap { UTType(filenameExtension: $0) }
        }
        guard !busy, panel.runModal() == .OK, let url = panel.url else { return }
        busy = true
        status = state?.word(.adding) ?? ""; statusOK = true
        Task {
            do {
                let s = try await Ask.addMod(app, path: url.path).answer()
                show(s)
                status = s.status?.text ?? ""; statusOK = s.status?.ok ?? true
            } catch { status = error.localizedDescription; statusOK = false }
            busy = false
        }
    }

    private func apply() {
        guard !busy else { return }
        busy = true
        status = state?.word(.applying) ?? ""; statusOK = true
        Task {
            do {
                let r = try await Ask.applyMods(app).answer()
                show(r.state)
                status = ([r.message] + r.lines).filter { !$0.isEmpty }.joined(separator: "\n"); statusOK = r.ok
            } catch { status = error.localizedDescription; statusOK = false }
            busy = false
        }
    }
}
