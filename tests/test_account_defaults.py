"""nn::account in every game: each function a game may call has an answer, with one local user, no Nintendo Account, no network.

No game here opens the console's account service (nn::account::Initialize is answered in shared/runtime/account.c), so the
library's own version of any other account function reads address 0. Each game's list of answers was made from what that game
had been seen to call, and left out 12 to 31 of these functions. Super Mario Bros. Wonder ended at the console's "add a user"
page (players' reports 129 to 132, 754 and 911). shared/runtime/account_defaults.c now answers the rest, after everything
else, and console_pages.c opens and closes nn::account's own pages.

Each game's real runtime_override() is built with that game's switches; tests/account_defaults.c asks it for every name and
calls the answers. macOS on Apple silicon with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_play_report import games, tables, with_lookup  # noqa: E402

PROGRAM = Path(__file__).with_name('account_defaults.c')
UID, USER, HANDLE = 'PNS0_3UidE', 'RKNS0_3UidE', 'RKNS0_10UserHandleE'
APPLICATION, ERROR = 'RKNS_13ApplicationIdE', 'RKNS_3err9ErrorCodeE'
#: {function: the arguments of each version of it}: what the libraries of twelve games (SDK 4 to 22) export for a game. The
#: rest of nn::account is for the console's own programs (making and deleting users, their profiles, their pin codes).
FUNCTIONS = {
    'Initialize': ['v'], 'GetUserCount': ['Pi'], 'GetUserExistence': [f'Pb{USER}'], 'ListAllUsers': [f'Pi{UID}i'],
    'ListOpenUsers': [f'Pi{UID}i', f'Pi{UID}iRKNS_3arp21ApplicationInstanceIdE'],
    'ListQualifiedUsers': [f'Pi{UID}i', f'Pi{UID}i{APPLICATION}'], 'GetLastOpenedUser': [UID],
    'GetNickname': [f'PNS0_8NicknameE{USER}'], 'LoadProfileImage': [f'PmPvm{USER}'], 'LoadProfileLargeImage': [f'PmPvm{USER}'],
    'GetProfileDigest': [f'PNS0_13ProfileDigestE{USER}'], 'ShowUserSelector': [f'{UID}RKNS0_21UserSelectionSettingsE'],
    'TrySelectUserImplicitly': [f'{UID}RKNS0_29ImplicitUserSelectionSettingsE',
                                f'{UID}NS0_20UserSelectionPurposeERKNS0_29ImplicitUserSelectionSettingsE'],
    'ShowUserCreator': ['v'], 'IsUserRegistrationRequestPermitted': ['Pb'], 'PromoteQualification': [USER],
    'ShowUserQualificationPromoter': [USER], 'OpenUser': [f'PNS0_10UserHandleE{USER}'],
    'OpenPreselectedUser': ['PNS0_10UserHandleE'], 'TryOpenPreselectedUser': ['PNS0_10UserHandleE'], 'CloseUser': [HANDLE],
    'GetUserId': [f'{UID}{HANDLE}'], 'PushOpenUsers': ['v'], 'PopOpenUsers': ['PiPNS0_10UserHandleEi'],
    'ListPushedOpenUsers': [f'{UID}i'], 'StoreSaveDataThumbnailImage': [f'{USER}PKvm', f'{USER}{APPLICATION}PKvm'],
    'DeleteSaveDataThumbnailImage': [USER, f'{USER}{APPLICATION}'], 'EnsureNetworkServiceAccountAvailable': [HANDLE],
    'IsNetworkServiceAccountAvailable': [f'Pb{HANDLE}'], 'GetNetworkServiceAccountId': [f'PNS0_23NetworkServiceAccountIdE{HANDLE}'],
    'EnsureNetworkServiceAccountIdTokenCacheAsync': [f'PNS0_12AsyncContextE{HANDLE}'],
    'LoadNetworkServiceAccountIdTokenCache': [f'PmPcm{HANDLE}'],
    'LoadCachedNintendoAccountInfo': [f'PNS0_25CachedNintendoAccountInfoE{HANDLE}Pvm'],
    'LoadNetworkServiceLicenseInfoAsync': [f'PNS0_37AsyncNetworkServiceLicenseInfoContextE{HANDLE}'],
    'ShowLicenseRequirementsForNetworkService': [HANDLE, f'{HANDLE}{ERROR}', USER, f'{USER}{ERROR}'],
    'CreateNintendoAccountAuthorizationRequest': [
        f'PNS0_42NintendoAccountAuthorizationRequestContextE{HANDLE}RKNS0_45NintendoAccountAuthorizationRequestParametersEPvm'],
    'CheckNetworkServiceAvailabilityAsync': ['PNS0_12AsyncContextE', 'PNS0_12AsyncContextERKNS0_27SystemProgramIdentificationE'],
}
#: A request to the account service. Its constructor and destructor stay the library's: they ask nobody.
REQUEST = [f'_ZN2nn7account12AsyncContext{name}' for name in ('6CancelEv', '7HasDoneEPb', '9GetResultEv', '14GetSystemEventEPNS_2os11SystemEventE')]
NAMES = [f'_ZN2nn7account{len(name)}{name}E{arguments}' for name, versions in FUNCTIONS.items() for arguments in versions] + REQUEST


def ask(game):
    """With every file of the game's runtime that names an account function, and the pages."""
    runtime = game[1] / 'runtime'
    also = [f for f in sorted(runtime.glob('*.c')) if f not in tables(runtime)
            and (f.name in ('console_pages.c', 'account_defaults.c') or '"_ZN2nn7account' in f.read_text())]
    return game[0], with_lookup(game, PROGRAM, also=also, arguments=NAMES)


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class AccountDefaults(unittest.TestCase):
    def test_every_account_function_has_an_answer(self):
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            asked = list(pool.map(ask, games()))
        self.assertGreater(len(asked), 35)
        for name, (code, output) in asked:
            with self.subTest(game=name):
                self.assertEqual(code, 0, output[-3000:])


if __name__ == '__main__':
    unittest.main()
