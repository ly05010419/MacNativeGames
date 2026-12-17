import SwiftUI

struct SupportedGames: View {
    @Environment(\.dismiss) private var dismiss
    @EnvironmentObject var model: Model
    @ObservedObject private var covers = GameCovers.shared
    let navigate: (String) -> Void
    @State private var query = ""
    @State private var selection: String?
    @State private var external: SupportEntry?
    var body: some View {
        VStack(spacing: 14) {
            HStack {
                Text(T.s("Supported games", "支持游戏列表")).font(.title2.bold())
                Text("\(SupportEntry.all.count)").foregroundStyle(.secondary)
                Spacer()
                TextField(T.s("Search games", "搜索游戏"), text: $query).frame(width: 190)
            }
            Table(SupportEntry.all.filter { $0.matches(query) }, selection: $selection) {
                TableColumn(T.s("Game", "游戏")) { game in
                    HStack {
                        icon(game)
                        VStack(alignment: .leading) {
                            Text(game.name).lineLimit(2)
                            if !GameCatalog.all.contains(game.id) {
                                Text(T.s("Outside Launcher", "需另行构建")).font(.caption).foregroundStyle(.secondary)
                            }
                        }
                    }.padding(.vertical, 3)
                }
                TableColumn(T.s("Version", "版本"), value: \.version).width(185)
                TableColumn(T.s("Status", "状态"), value: \.status).width(120)
            }
            .contextMenu(forSelectionType: String.self) { ids in
                if let id = ids.first {
                    Button(T.s("Open game details", "查看游戏")) { activate(id) }
                }
            } primaryAction: { ids in
                if let id = ids.first { activate(id) }
            }
            .sheet(item: $external) { game in
                VStack(alignment: .leading, spacing: 16) {
                    Text(game.name).font(.title2.bold())
                    Text(game.version + " · " + game.status)
                    Text(T.s("This game is built outside the Launcher.", "本款游戏需要在安装器之外单独构建。"))
                    HStack {
                        Link(T.s("Build instructions", "查看构建说明"), destination: instructions(game.id))
                        Spacer()
                        Button(T.s("Back", "返回")) { external = nil }.keyboardShortcut(.cancelAction)
                    }
                }.padding(24).frame(width: 440)
            }
            Text(T.s("Double-click a game to open its details.", "双击游戏进入详情页")).font(.caption).foregroundStyle(.secondary)
            HStack {
                Link(T.s("Source · Repository README", "资料来源 · 仓库首页（构建时快照）"),
                     destination: URL(string: "https://github.com/ly05010419/MacNativeGames#readme")!)
                Spacer()
                Button(T.s("Done", "完成")) { dismiss() }.keyboardShortcut(.defaultAction)
            }
        }.padding(22).frame(width: 800, height: 560)
    }

    private func activate(_ id: String) {
        if GameCatalog.all.contains(id) {
            navigate(id)
            dismiss()
        } else {
            external = SupportEntry.all.first { $0.id == id }
        }
    }

    private func instructions(_ id: String) -> URL {
        let folder = ["witcher3": "w3", "mahjong": "mj2013", "aoc": "aocx"][id] ?? id
        let path = id == "ra2" ? "windows_games/ra2/install.md" : "games/\(folder)/README.md"
        return URL(string: "https://github.com/ly05010419/MacNativeGames/blob/main/" + path)!
    }

    @ViewBuilder private func icon(_ game: SupportEntry) -> some View {
        let app = model.installed.first { $0.game == game.id }
        let path = GameCard.picturePath(of: app) ?? GameCard.coverPath(game.id, app)
        if let picture = CoverImages.shared.cover(at: path)?.picture {
            Image(nsImage: picture).resizable().scaledToFill().frame(width: 36, height: 36)
                .clipShape(RoundedRectangle(cornerRadius: 7))
        } else {
            Text(game.id.prefix(3).uppercased()).font(.caption.bold()).foregroundStyle(.white)
                .frame(width: 36, height: 36).background(Color.indigo.gradient, in: RoundedRectangle(cornerRadius: 7))
        }
    }
}
