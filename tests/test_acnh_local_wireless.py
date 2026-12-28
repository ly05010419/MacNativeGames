"""Animal Crossing's local wireless (nn::ldn): every function the game imports has an answer.

shared/runtime/system_services.c answers nn::ldn::Initialize by name, so the library's own never opens its client. A function
left to the library loads that client and calls through it at once (sdk+0x55e510 in 3.0.3), which ends the game on a null
pointer. Until 2026-12-23 eight of the game's 25 were answered, and one of those said that the state change event was made when
it was not: the game asks it (main+0x148160), and the library ends a game that asks an event nobody made. Found in the code; no
player reported it."""
import re
import unittest

from game_build import ROOT, game_text

RESULTS = '''
10DisconnectEv 11OpenStationEv 11ScanPrivateEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi
13CreateNetworkERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_10UserConfigE
14ConnectPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiNS0_13ConnectOptionE
14DestroyNetworkEv 14GetIpv4AddressEPNS0_11Ipv4AddressEPNS0_10SubnetMaskE 14GetNetworkInfoEPNS0_11NetworkInfoE
15OpenAccessPointEv 16GetNetworkConfigEPNS0_13NetworkConfigE 16SetAdvertiseDataEPKvm
20CreateNetworkPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiPKNS0_12AddressEntryE
20GetSecurityParameterEPNS0_17SecurityParameterE 22SetStationAcceptPolicyENS0_12AcceptPolicyE
4ScanEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi 6RejectENS0_11Ipv4AddressE
7ConnectERKNS0_11NetworkInfoERKNS0_14SecurityConfigERKNS0_10UserConfigEiNS0_13ConnectOptionE
'''.split()                                  # nothing here opens a network: the game is told so
NOTHING = '''
10InitializeEv 8FinalizeEv 8GetStateEv 12CloseStationEv 16CloseAccessPointEv 19GetDisconnectReasonEv
'''.split()                                  # state none, no reason, nothing to close
EVENT = '22AttachStateChangeEventEPNS_2os15SystemEventTypeE'                    # an event that is made and never comes
LIBRARY = ['20MakeBroadcastAddressENS0_11Ipv4AddressENS0_10SubnetMaskE']      # arithmetic, no client


class LocalWireless(unittest.TestCase):
    def test_every_import_is_answered(self):
        self.assertEqual(len(RESULTS + NOTHING + LIBRARY) + 1, 25)
        text = game_text(ROOT / 'games/acnh/runtime/system_services.c')
        answered = re.findall(r'\{"_ZN2nn3ldn(\w+)", (\w+)\}', text)
        self.assertEqual(sorted(answered), sorted([(n, 'fail_res') for n in RESULTS] + [(n, 'ok') for n in NOTHING] +
                                                  [(EVENT, 'ldn_attach_state_event')]))
        self.assertRegex(text, r'void ldn_attach_state_event\(void \*event\) \{.*hle_bind_system_event\(event, 0\);')


if __name__ == '__main__':
    unittest.main()
