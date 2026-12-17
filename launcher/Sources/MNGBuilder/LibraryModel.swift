import Foundation

struct SupportEntry: Identifiable {
    let id, english, chinese, version, status: String
    init(_ key: String, _ en: String, _ cn: String, _ v: String, _ cv: String, _ s: String, _ cs: String) {
        id = key
        english = en
        chinese = cn
        version = T.s(v, cv)
        status = T.s(s, cs)
    }
    var name: String { T.s(english, chinese) }
    func matches(_ query: String) -> Bool {
        if query.isEmpty { return true }
        let aliases = ["tk2":"totk2 王泪 NS2", "totk":"王泪 NS1", "bw2":"botw2 野炊 NS2", "botw":"野炊 NS1"]
        let words = [english, chinese, id, aliases[id] ?? "", T.gameName(id), GameCatalog.all.contains(id) ? T.gameConsole(id) : ""]
            .joined(separator: " ").folding(options: [.caseInsensitive, .diacriticInsensitive], locale: .current)
        return query.split(whereSeparator: { $0.isWhitespace }).allSatisfy {
            words.contains(String($0).folding(options: [.caseInsensitive, .diacriticInsensitive], locale: .current))
        }
    }
}

enum ShelfFilter: Int, CaseIterable {
    case all, installed, missing
    var title: String {
        switch self {
        case .all: T.s("All", "全部显示")
        case .installed: T.s("Installed", "已安装")
        case .missing: T.s("Not installed", "未安装")
        }
    }
    func games(_ catalog: [String], installed: Set<String>, matching query: String) -> [String] {
        catalog.filter { key in
            (self == .all || installed.contains(key) == (self == .installed)) &&
            (query.isEmpty || SupportEntry.all.first { $0.id == key }?.matches(query) == true)
        }
    }
}
