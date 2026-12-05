import Combine
import SwiftUI

/// What an add-on draws on a case's front (make_app.py --add-on <folder>): its Swift files are built with these
/// sources, and its CoverAddOns.swift replaces this repository's, which has none. The open-source Launcher draws every
/// case flat, its game's own picture (the icon its build made from the player's files) or plain; any picture in 3D is
/// an add-on's (user 2026-12-01: "开源版本 没有 3d效果 盒子用平的 3d效果 都是 私有代码"). CoverFront asks the add-on
/// first and draws the flat picture where it has nothing.
protocol CoverAddOn {
    /// The entry a development build starts on, and the one a release draws (nil: none, the flat picture).
    var startChoice: Int? { get }
    var releaseChoice: Int? { get }
    /// The insert of `game` under `choice`, or nil where the add-on has nothing for it. `picturePath` is the picture
    /// the case shows (`picture`, decoded); `lean` is the case's (caseParallax); `size` the insert's; the picture is cut
    /// at `center` across and drawn `margin` times taller than the insert (CroppedPicture).
    @MainActor func art(game: String, choice: Int, picture: PlatformImage, picturePath: String, lean: CGPoint, size: CGSize,
                        center: CGFloat, margin: CGFloat) -> AnyView?
    /// The cases' pictures, the middle one first then outwards (HomePage): the add-on may make what it draws ahead.
    @MainActor func prepare(_ pictures: [String])
    /// The maintainer's test controls at the stage's bottom-right corner, in a development build only (HomePage): the
    /// add-on's choice and slow motion (1: normal). The open-source Launcher has none (user 2026-12-01: "开源 用户版 不要
    /// 三个测试按钮", "只能我自己调整 代码私有").
    @MainActor func testControls(choice: Binding<Int>, slowMotion: Binding<Int>) -> AnyView?
    /// Before any window (App.swift): an add-on's own command-line step, which exits when it ran one.
    func commandLine()
    /// The add-on's own picture of `game`, shown ahead of the window's (GameCovers, then the built app's icon;
    /// GameCard.coverPath), or nil where it has none, or none yet: asking may start getting it, and the add-on sends
    /// CoverAddOnChanges when it is there. None by default.
    @MainActor func picturePath(game: String) -> String?
    /// Where across that picture the case's front is cut, 0 left ... 1 right (CoverFront's `center`); nil: the middle.
    /// Used only while the case shows the add-on's own picture.
    @MainActor func pictureCenter(game: String) -> CGFloat?
}

extension CoverAddOn {
    @MainActor func picturePath(game: String) -> String? { nil }
    @MainActor func pictureCenter(game: String) -> CGFloat? { nil }
}

/// Sent by an add-on when what it can draw changes (a scene it made): the cases ask it again.
final class CoverAddOnChanges: ObservableObject {
    static let shared = CoverAddOnChanges()
    func changed() { objectWillChange.send() }
}

/// The add-on's entry the cases draw (nil: none). The release's, by default (the iPhone has no controls); the Mac's
/// development build sets the one its controls chose (HomePage).
struct CoverAddOnChoiceKey: EnvironmentKey {
    static var defaultValue: Int? { coverAddOn?.releaseChoice }
}
extension EnvironmentValues {
    var coverAddOnChoice: Int? {
        get { self[CoverAddOnChoiceKey.self] }
        set { self[CoverAddOnChoiceKey.self] = newValue }
    }
}

/// The order to get the cases' pictures ready ahead (CoverAddOn.prepare), the Mac's and the iPhone's.
enum CaseOrder {
    /// The items from `middle` outwards: it, then one each side, two each side, ...
    static func outwards<T>(_ items: [T], from middle: Int) -> [T] {
        guard !items.isEmpty else { return [] }
        let m = min(max(middle, 0), items.count - 1)
        var out = [items[m]]
        for d in 1..<max(items.count, 1) {
            if m + d < items.count { out.append(items[m + d]) }
            if m - d >= 0 { out.append(items[m - d]) }
        }
        return out
    }
}
