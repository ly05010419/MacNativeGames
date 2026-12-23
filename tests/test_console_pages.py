"""The console's own pages (eShop, web, error message, amiibo settings), in every game: one opens and the player closes it.

A game opens such a page through nn::applet in the library that comes with its files. The library asks nn::am, an interface no
game here opens (nn::oe is answered function by function), so a page the runtime had no answer of its own for read address 0:
Mario Kart 8 Deluxe at its shop page (players' reports 460 and 1178), and ten of the twelve games whose files were looked at
had such a page or console setting left. shared/runtime/console_pages.c now answers nn::applet itself, after everything else.

GameShare is one more of these pages, opened by nn::streamplay in the Switch 2 games. The answer used to write 0x40 bytes to a
struct of 4 on the game's stack, over its return address: Donkey Kong Bananza ended at the button (reports 888 and 890).

Each game's real runtime_override() is built with that game's switches and tests/console_pages.c opens pages through its
answers, in the order the library does. macOS on Apple silicon with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_play_report import games, with_lookup  # noqa: E402

PROGRAM = Path(__file__).with_name('console_pages.c')
#: What a game tells the console about its buttons, its pictures and recordings, its sleep and its lights, as the libraries
#: (SDK 4 to 21) export it. Their own versions ask nn::am too.
SETTINGS = [
    *(f'_ZN2nn2oe{name}Ev' for name in (
        '31EnterExitRequestHandlingSection', '31LeaveExitRequestHandlingSection', '15EnableRecording', '16DisableRecording',
        '13MuteRecording', '15UnmuteRecording', '16EnableScreenShot', '17DisableScreenShot', '33EnableAlbumImageTakenNotification',
        '34DisableAlbumImageTakenNotification', '17EnableCrashReport', '18DisableCrashReport', '23BeginBlockingHomeButton',
        '21EndBlockingHomeButton', '35BeginBlockingHomeButtonShortPressed', '33EndBlockingHomeButtonShortPressed',
        '38BeginHandlingCaptureButtonShortPressed', '36EndHandlingCaptureButtonShortPressed', '25BeginMediaPlaybackSection',
        '23EndMediaPlaybackSection', '29BeginAutoSleepDisabledSection', '27EndAutoSleepDisabledSection', '18ReportUserIsActive',
        '20SwitchLcdBacklightOn', '21SwitchLcdBacklightOff')),
    '_ZN2nn2oe35BeginBlockingHomeButtonShortPressedENS_8TimeSpanE', '_ZN2nn2oe33SuppressDisablingSleepTemporarilyENS_8TimeSpanE',
    '_ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE', '_ZN2nn2oe29SetScreenShotImageOrientationENS_5album16ImageOrientationE',
    '_ZN2nn2oe27SetTvPowerStateMatchingModeENS0_24TvPowerStateMatchingModeE', '_ZN2nn2oe23SetWirelessPriorityModeENS0_20WirelessPriorityModeE',
    '_ZN2nn2oe30InitializeCopyrightFrameBufferEPvm', '_ZN2nn2oe17SetCopyrightImageEPKvmiiiiNS0_16WindowOriginModeE', '_ZN2nn2oe22SetCopyrightVisibilityEb',
    '_ZN2nn2oe40SendServerMaintenanceOverlayNotificationENS_4time9PosixTimeE', '_ZN2nn2oe40SendServerMaintenanceOverlayNotificationENS_4time9PosixTimeES2_',
    '_ZN2nn3err21ReportMultimediaErrorENS_6ResultERKN5movie25MultimediaTelemetryReportE',
    '_ZN2nn2pl11BeginVrModeEv', '_ZN2nn2pl9EndVrModeEv', '_ZN2nn2pl8IsVrModeEv',
    '_ZN2nn6applet35RequestExitLibraryAppletOrTerminateEPNS_2am7service15IAppletAccessorENS_8TimeSpanE',
    # two pages whose library functions first ask a service this Mac does not have
    '_ZN2nn3hid24ShowControllerStrapGuideEv', '_ZN2nn3hid24ShowControllerStrapGuideERKNS0_13StrapGuideArgE', '_ZN2nn3aoc25ShowAddOnContentLostErrorEPKii']


def ask(game):
    """With the Switch 2 answers, which are asked first (Fire Emblem's are in a file that also needs the AV1 library's header)."""
    also = [f for f in (game[1] / 'runtime/console_pages.c', game[1] / 'runtime/ns2_host.c') if f.exists() and '<dav1d/' not in f.read_text()]
    return game[0], with_lookup(game, PROGRAM, also=also, arguments=SETTINGS)


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class ConsolePages(unittest.TestCase):
    def test_a_page_opens_and_the_player_closes_it(self):
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            asked = list(pool.map(ask, games()))
        self.assertGreater(len(asked), 35)
        done = {output for _, (code, output) in asked if code == 0}
        for name, (code, output) in asked:
            with self.subTest(game=name):
                self.assertEqual(code, 0, output[-3000:])
        self.assertEqual(len(done), 1, f'every game goes through the same checks: {done}')


if __name__ == '__main__':
    unittest.main()
