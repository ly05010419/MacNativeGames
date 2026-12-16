import Foundation

/// The Launcher's name in a build error or crash report (tools/builder_jobs/build_errors.py, error_reports.py): a release by
/// its version, a development build by its commit. A development build's version is make_app.py's placeholder ("1.0"):
/// 2026-12-13 two crash reports from the test Launcher said only that. Tested on its own: launcher/tests/test_launcher_reported_version.py.
enum LauncherVersion {
    /// "1.2.4" for a release, "dev 90d8d964" for a development build.
    static func reported(_ info: [String: Any], release: Bool) -> String {
        let version = info["CFBundleShortVersionString"] as? String ?? ""
        if release { return version }
        guard let commit = info["MNGSourceCommit"] as? String, !commit.isEmpty else { return "dev " + version }
        return "dev " + commit.prefix(8)
    }
}
