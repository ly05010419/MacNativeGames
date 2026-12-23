import AppKit
import SwiftUI

// Where files are dropped on the window: the whole of it for a code update, the Build page's areas for a game's files.
// launcher/tests/test_launcher_drops.py builds this with CodeNews.swift alone and drags files over it.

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

/// A dashed area that takes dropped files, with a button that opens a panel for the same.
struct DropZone: View {
    let hint: String
    let button: String
    let directories: Bool
    let busy: Bool
    let take: ([URL]) -> Void
    @State private var over = false

    var body: some View {
        VStack(spacing: 8) {
            Image(systemName: "square.and.arrow.down.on.square").font(.system(size: 26)).foregroundStyle(.secondary)
            Text(hint).font(.callout).foregroundStyle(.secondary).multilineTextAlignment(.center)
            Button(button, action: choose).disabled(busy)
        }
        .frame(maxWidth: .infinity)
        .padding(16)
        .background(RoundedRectangle(cornerRadius: 10).fill(over ? Color.accentColor.opacity(0.12) : Color.secondary.opacity(0.06)))
        .overlay(RoundedRectangle(cornerRadius: 10).strokeBorder(over ? Color.accentColor : Color.secondary.opacity(0.4),
                                                                  style: StrokeStyle(lineWidth: 1.5, dash: [6, 4])))
        .onDrop(of: [.fileURL], isTargeted: $over) { providers in
            guard !busy else { return false }
            for p in providers {
                _ = p.loadObject(ofClass: URL.self) { url, _ in
                    if let url { DispatchQueue.main.async { take([url]) } }
                }
            }
            return true
        }
    }

    private func choose() {
        if let urls = Self.pick(directories: directories) { take(urls) }
    }

    /// The open panel of the drop area and of the Choose Again button: nil when cancelled.
    static func pick(directories: Bool) -> [URL]? {
        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = directories
        panel.canChooseDirectories = directories
        panel.canChooseFiles = true
        return panel.runModal() == .OK ? panel.urls : nil
    }
}
