#!/usr/bin/env python3
"""MacNativeGames' own cheats for Tears of the Kingdom 1.4.3 (build id 277178B7DBA1B6D4), written as Atmosphère cheat
programs (the format runtime/cheat_vm.c runs) and built into the app: runtime/cheats_mng.h, which this script writes.
The 金手指 page lists them above the downloaded file's cheats (user 2026-12-11: "只做1，其他不要：1. 可以自己补，用现有的
金手指页就行"; "金手指 做完").

    python3 games/totk/scripts/make_mng_cheats.py           write runtime/cheats_mng.h
    python3 games/totk/scripts/make_mng_cheats.py --check   exit 1 when the header is not what this script writes
    python3 games/totk/scripts/make_mng_cheats.py --text    print the cheat file (to try it as <data>/cheats/<bid>.txt)

Where the numbers come from (all 1.4.3, read in the running game on a save copy, 2026-12-11):
- The GameData manager: the pointer at main+0x3ad66b0 (found by KyuubiRan's MIT fork, codex/totk-mods-auto-pickup
  680ace31, inventory_editor_v143.h). Its value tables follow every 0x60 bytes, the data pointer of table k at
  +0x18+0x60k: Bool +0x18, Int +0xd8, Float +0x198, IntArray +0x138, String64Array +0x678. In memory each table's
  count equals the entry count of GameData/GameDataList.Product.140.byml in the player's own RomFS (Bool 21414, Int
  5675, Float 56, IntArray 589, String64Array 281), and an entry's place is its place in that list.
- Entry layouts (the game's getBool at main+0x4561c; the dumps): Bool 0x18 bytes, value byte +0x16; Int and Float 0x28
  bytes, value +0x1c; IntArray 0x40 bytes, data pointer +0x28 (4-byte elements); String64Array 0x90 bytes, data
  pointer +0x78, elements 0x50 bytes with the text at +0xc. Seen values: rupees 75,000, max life 152 (quarters), max
  stamina 3000.0, max battery 48000.0, slots weapon 20 / bow 14 / shield 20, materials 999, empty places -1 and "".
- The player: main+0x3ada4e0 is the head of a list whose one node lies at PlayerComponent+0x910 (the node points
  back to the head; PlayerComponent+0x8f8 points to itself). [PlayerComponent+0x18] = the player actor, [actor+0x228]
  = its components, +0x160 the effect (buff) component, +0x2f8 the life component (as in the fork). Effect: +0x154
  buff type, +0x158 level, +0x15c frames left (30 a second); +0x178 = 0x65f40000 and +0x1ac = 0x9a88e165 identify
  it (the fork checks the same). Life: [+0x1838] the max-life property, value at +8.
- Buff types and their top levels: the fork's player_editor_v143.h (from the game's CookingTable): attack 14, defence
  26; types 1-3 go to level 2, 4 8 14-17 20 26-28 41 43 to level 3.
- An added weapon's life: its MaxLife in the player's own RomFS (Pack/Actor/<actor>.pack.zs, Life/LifeParameters):
  Master Sword (Weapon_Sword_070) 40, Hylian Shield (Weapon_Shield_030) 800, Demon King's Bow (Weapon_Bow_166) 42.
- Code (Autobuild costs and the shrine checks): the sites the fork found and checks (cheats_autobuild_v143.h,
  cheats_shrine_v143.h), each written here only while it is still the retail word, so another build gets nothing.
"""
import argparse
import sys
from pathlib import Path

BID = '277178B7DBA1B6D4'
HEADER = Path(__file__).resolve().parents[1] / 'runtime' / 'cheats_mng.h'

GAMEDATA = 0x3ad66b0           # main: the GameData manager
PLAYER_LIST = 0x3ada4e0        # main: the PlayerComponent list head
PC_NODE, PC_SELF, PC_ACTOR = 0x910, 0x8f8, 0x18
ACTOR_PARTS, PART_EFFECT, PART_LIFE = 0x228, 0x160, 0x2f8
BOOL, INT, FLOAT, INTARRAY, STR64ARRAY = 0x18, 0xd8, 0x198, 0x138, 0x678


def value_at(i): return i * 0x28 + 0x1c      # Int, Float
def intarray(i): return i * 0x40 + 0x28
def str64array(i): return i * 0x90 + 0x78
def bool_at(i): return i * 0x18 + 0x16


# GameDataList places (file order = place in memory)
RUPEE, MAX_LIFE = 4190, 4198                         # Int PlayerStatus.CurrentRupee, PlayerStatus.MaxLife
MAX_ENERGY, MAX_STAMINA = 35, 36                     # Float PlayerStatus.MaxEnergy, PlayerStatus.MaxStamina
BOW_SLOTS, SHIELD_SLOTS, WEAPON_SLOTS = 53, 70, 82   # IntArray Pouch.*.ValidNum
MATERIALS, DEVICES = 61, 71                          # IntArray Pouch.Material / SpecialParts .Content.StockNum
WEAPON_LIFE, BOW_LIFE, SHIELD_LIFE = 79, 51, 68      # IntArray Pouch.*.Content.Life
WEAPON_NAMES, BOW_NAMES, SHIELD_NAMES, ARMOR_NAMES = 22, 12, 18, 9   # String64Array Pouch.*.Content.Name
CAPSULE_ALLOWED = 11091                              # Bool IsEnableSpecialPartsCapsule (Murmur3 1c96382f)


# --- a small assembler for the Atmosphère cheat format (dmnt cheat VM) -------------------------------------------------
def w(*words): return [f'{x:08X}' for x in words]
def hi_lo(v): return (v >> 32) & 0xffffffff, v & 0xffffffff
def load_main(r, off): return w(0x58000000 | r << 16 | off >> 32, off & 0xffffffff)          # r = [main + off]
def load_n(n, r, off): return w(0x50001000 | n << 24 | r << 16 | off >> 32, off & 0xffffffff)   # r = [r + off]
def load(r, off): return load_n(8, r, off)
def add(r, v): return w(0x78000000 | r << 16, v)
def sub(r, v): return w(0x78001000 | r << 16, v)
def put(n, r, v, step=False): return w(0x60000000 | n << 24 | r << 16 | (0x1000 if step else 0), *hi_lo(v))   # [r] = v
def setr(r, v): return w(0x40000000 | r << 16, *hi_lo(v))
def mov(r, s): return w(0x98900000 | r << 16 | s << 12)
def if_regs(n, cond, a, b): return w(0xC0000000 | n << 20 | cond << 16 | a << 12 | 5 << 8 | b << 4)   # if a <cond> b
def if_cmp(n, cond, r, v):   # if r <cond> v   (1 >, 2 >=, 3 <, 4 <=, 5 ==, 6 !=; unsigned)
    head = 0xC0000000 | n << 20 | cond << 16 | r << 12 | 4 << 8
    return w(head, *hi_lo(v)) if n == 8 else w(head, v)
def if_main(cond, off, v): return w(0x14000000 | cond << 16 | off >> 32, off & 0xffffffff, v)   # if [main + off] (4)
def end(): return w(0x20000000)
def loop(r, n): return w(0x30000000 | r << 16, n)
def loop_end(r): return w(0x31000000 | r << 16)
def save(slot, r): return w(0xC1000010 | slot << 16 | r << 8)       # saved[slot] = r
def restore(r, slot): return w(0xC1000000 | r << 16 | slot << 8)    # r = saved[slot]
def code(off, v): return w(0x04000000 | off >> 32, off & 0xffffffff, v)   # [main + reg 0 (0) + off] = v (4)

F, E, D, C, B, A, I, L, V, N = 15, 14, 13, 12, 11, 10, 9, 8, 7, 6
EQ, NE, LT = 5, 6, 3


def gamedata(at, table, r=F): return load_main(r, at['gamedata']) + load(r, table)


def player_part(at, part):
    """F = the player's component `part` (D = the actor), inside one block to close with end(): the list node,
    PlayerComponent's pointer to itself, then actor -> parts -> part. A pointer the game has not set fails quietly."""
    return (load_main(F, at['player_list']) + sub(F, PC_NODE) + mov(E, F) + load(E, PC_SELF) + if_regs(8, EQ, E, F) +
            load(F, PC_ACTOR) + mov(D, F) + load(F, ACTOR_PARTS) + load(F, part))


def effect(at):   # F = the effect component, three blocks to close
    return (player_part(at, PART_EFFECT) + mov(E, F) + load_n(4, E, 0x178) + if_cmp(4, EQ, E, 0x65f40000) +
            mov(E, F) + load_n(4, E, 0x1ac) + if_cmp(4, EQ, E, 0x9a88e165))


THIRTY_MINUTES = 0x4752F000   # 54,000.0 frames


def buff(at, kind, level):
    """The effect pinned to `kind` at `level` with 30 minutes left for as long as the cheat is on."""
    return effect(at) + add(F, 0x154) + put(4, F, kind, True) + put(4, F, level, True) + put(4, F, THIRTY_MINUTES) + end() * 3


def current_buff_top(at):
    """The meal effect the player has now, at its top level, 30 minutes left; nothing without one."""
    def set_level(lv): return mov(A, F) + add(A, 0x158) + put(4, A, lv, True) + put(4, A, THIRTY_MINUTES)
    body = effect(at) + mov(B, F) + load_n(4, B, 0x154)
    body += if_cmp(4, 2, B, 1) + if_cmp(4, 4, B, 3) + set_level(2) + end() * 2
    for t in (4, 8, 14, 15, 16, 17, 20, 26, 27, 28, 41, 43):
        body += if_cmp(4, EQ, B, t) + set_level(3) + end()
    return body + end() * 3


def fill_stock(at, place, count, to):
    """Every stack of a pouch list below `to` raised to it; empty places (-1) left alone."""
    return (gamedata(at, INTARRAY) + load(F, intarray(place)) + loop(I, count) + mov(B, F) + load_n(4, B, 0) +
            if_cmp(4, LT, B, to) + put(4, F, to) + end() + add(F, 4) + loop_end(I))


def text_words(name):
    raw = name.encode()
    assert len(raw) < 24, name
    raw = raw.ljust(24, b'\0')
    return [int.from_bytes(raw[i:i + 8], 'little') for i in (0, 8, 16)]


def store(n, s, r, step=False): return w(0xA0000000 | n << 24 | s << 20 | r << 16 | (0x1000 if step else 0))   # [r] = s
def if_mem(n, cond, s, a, off): return w(0xC0000000 | n << 20 | cond << 16 | s << 12 | 2 << 8 | a << 4 | off >> 32, off & 0xffffffff)   # if s <cond> [a + off]


def add_items(at, names_place, items, places, slots_place=None, life_place=None, life=None):
    """Once each time the cheat is switched on (saved value 0 still 0): each item the pouch does not have yet goes into
    its first empty place (only below the pouch's slot count when it has one); nothing when there is no room. With a
    life list, `life` (one per item) goes into the same place of it. Registers: 0 stays 0, 1-3 the name's three words,
    4 the first place, 5 its life, 7 the slot count, 11 holds 1."""
    Z, W0, W1, W2, BASE, LIFE, ONE = 0, 1, 2, 3, 4, 5, 11
    out = restore(N, 0) + if_cmp(4, EQ, N, 0) + setr(ONE, 1)
    out += gamedata(at, STR64ARRAY, BASE) + load(BASE, str64array(names_place))
    out += gamedata(at, INTARRAY, LIFE) + load(LIFE, intarray(life_place)) if life_place is not None else []
    out += gamedata(at, INTARRAY, V) + load(V, intarray(slots_place)) + load_n(4, V, 0) if slots_place is not None else setr(V, places)
    for k, item in enumerate(items):
        w0, w1, w2 = text_words(item)
        out += setr(W0, w0) + setr(W1, w1) + setr(W2, w2) + mov(F, BASE) + mov(L, LIFE) + mov(C, Z) + mov(D, Z) + mov(A, Z)
        out += loop(I, places)
        out += if_mem(8, EQ, W0, F, 0xc) + if_mem(8, EQ, W1, F, 0x14) + if_mem(8, EQ, W2, F, 0x1c) + mov(D, ONE) + end() * 3
        out += if_mem(1, EQ, Z, F, 0xc) + if_regs(8, EQ, C, Z) + if_regs(8, LT, A, V) + mov(C, F) + mov(E, L) + end() * 3
        out += add(F, 0x50) + add(L, 4) + add(A, 1) + loop_end(I)
        out += if_regs(8, EQ, D, Z) + if_regs(8, NE, C, Z) + add(C, 0xc) + store(8, W0, C, True) + store(8, W1, C, True) + store(8, W2, C)
        if life_place is not None: out += put(4, E, life[k])
        out += end() * 2
    return out + save(0, ONE) + end()


def patch(sites):
    """Code words, each written only while it is still the retail word."""
    out = []
    for off, old, new in sites:
        out += if_main(EQ, off, old) + code(off, new) + end()
    return out


def patch_atomic(sites):
    """Code words, written together only while every site still holds its retail word."""
    return (sum((if_main(EQ, off, old) for off, old, _ in sites), []) +
            sum((code(off, new) for off, _, new in sites), []) +
            end() * len(sites))


MOV_W8_WZR, MOV_W0_WZR, NOP = 0x2a1f03e8, 0x2a1f03e0, 0xd503201f
AUTOBUILD = [  # Autobuild's missing-part Zonaite: the two UI totals and the builder's budget read 0 (ldr w8,[x0,#0x48]),
    # and the AutoBuilder debit (bl 0x209b754, its result unused: mov x0,x19 follows) is skipped
    (0x81ad78, 0xb9404808, MOV_W8_WZR), (0x81ae20, 0xb9404808, MOV_W8_WZR), (0x1d40bf4, 0xb9404808, MOV_W8_WZR),
    (0x1d3c52c, 0x940d7c8a, NOP)]
SHRINE = [  # Autobuild's three "in a SmallDungeon" calls (bl 0x4cb1a0, then tbz/tbnz w0: admission, wheel, hint) say no
    (0x1d015fc, 0x979f26e9, MOV_W0_WZR), (0x2181600, 0x978d26e8, MOV_W0_WZR), (0x7113d4, 0x97f6e773, MOV_W0_WZR)]


def bl(at, to): return 0x94000000 | ((to - at) >> 2 & 0x3ffffff)


# The Nintendo Switch 2 Edition (build id 6FC84352F8FF2990): 1.4.3's code compiled again (user 2026-12-12: "ns2的 王国 要和
# ns1一样都有"). Its addresses found by matching 1.4.3's code (each site's neighbours the same instructions up to register
# numbers and branch targets; the data pointers by the instructions that load them: GameData 143 loads, the list head
# the one reader at 1.4.3 cace7c / Edition d18cc8), then read in its running game on a save copy (run k1-chain,
# 2026-12-12): every table count, entry layout, the values above, PlayerComponent's node and self pointer, the actor
# "Player", the effect component's two identifying words and the life component as in 1.4.3; its GameDataList is
# 1.4.3's byte for byte (so the places are). The words: ldr w8,[x0,#0x48] as in 1.4.3; each bl to its own target
# (the AutoBuilder debit 0x213776c, SmallDungeon 0x2188e0).
TK2_DEBIT, TK2_SMALL_DUNGEON = 0x213776c, 0x2188e0
TK2_AUTOBUILD = [(0x6a6684, 0xb9404808, MOV_W8_WZR), (0x6a6734, 0xb9404808, MOV_W8_WZR), (0x1dc3264, 0xb9404808, MOV_W8_WZR),
                 (0x1dbeb94, bl(0x1dbeb94, TK2_DEBIT), NOP)]
TK2_SHRINE = [(site, bl(site, TK2_SMALL_DUNGEON), MOV_W0_WZR) for site in (0x1d7c610, 0x2226d64, 0x7c6068)]
BID_TK2 = '6FC84352F8FF2990'
BUILDS = {
    'v143': dict(bid=BID, game='1.4.3', define=None, gamedata=GAMEDATA, player_list=PLAYER_LIST, autobuild=AUTOBUILD, shrine=SHRINE),
    'tk2': dict(bid=BID_TK2, game='the Nintendo Switch 2 Edition', define='GAME_TOTK2', gamedata=0x3c21540,
                player_list=0x3c253c0, autobuild=TK2_AUTOBUILD, shrine=TK2_SHRINE),
}

# Breath of the Wild 1.9.0 (build id CD57B23FA4BBAD65; issue 2652): main+0x7b08f4 is the wear of a weapon, bow or shield in
# use, and nothing else. It hands the life's address to the code that takes damage off a life (main+0xb952b8); the cheat
# hands it a spare word of its own stack instead (add x1, sp, #8 for mov x1, x0) and answers "not changed" (mov w21, wzr
# for mov w21, w0). The collection's cheats test for a -1 beside the life in the shared code: that needs a code cave (one
# on the app's own code, one past main), and a felled tree's trunk is a weapon with that -1 too, so it could not be cut
# into wood any more (2026-12-27, the running game).
BOTW190_DURABILITY = [(0x7b09e4, 0xaa0003e1, 0x910023e1), (0x7b09f8, 0x2a0003f5, 0x2a1f03f5)]
# The downloaded 1.9.0 file has "生命不减" (0xcc7174, 0xcc4e70) and a separate "生命锁定（第二部分）" (0xcc4e50, the
# ice-water damage), "无限耐力" (0xcc7430) and "箭矢不减" (0xd939c0). The app's own versions write the same words, but
# each behind its retail-word check, and the health cheat covers the ice-water site in the same switch.
BOTW190_INVINCIBLE = [(0xcc7174, 0xb9000013, NOP), (0xcc4e70, 0xb90002b9, NOP), (0xcc4e50, 0x97fb411a, NOP)]
BOTW190_STAMINA = [(0xcc7430, 0xbd00a668, NOP)]
BOTW190_ARROWS = [(0xd939c0, 0x4b160128, 0x51000128)]   # SUB W8, W9, #0: the count is left as it is
BUILDS['botw190'] = dict(bid='CD57B23FA4BBAD65', game='Breath of the Wild 1.9.0', define='GAME_BOTW190',
                         durability=BOTW190_DURABILITY, invincible=BOTW190_INVINCIBLE, stamina=BOTW190_STAMINA,
                         arrows=BOTW190_ARROWS)

# Breath of the Wild Nintendo Switch 2 Edition 1.9.0 (build id 417ADA05F4C747CD): main+0x428a94 is the same equipment wear
# function (the identical seven words at main+0x428b80..0x428b98 around the damage-subtract virtual call, spare stack slot
# [sp, #8] free on the normal path): hands [sp, #8] instead of the life address and answers "not changed", leaving felled
# tree trunks and unrelated code untouched.
BOTW2_DURABILITY = [(0x428b84, 0xaa0003e1, 0x910023e1), (0x428b98, 0x2a0003f5, 0x2a1f03f5)]
# Same three extra cheats as Breath of the Wild 1.9.0, ported to the NS2 Edition's main.elf (verified against retail NSO,
# bw2_runtime_sites.txt and main.sites.tsv):
# - Invincible (including ice water): PlayerInfo::setLife (0x961814 -> 0x96183c str w19,[x0]), PlayerLifeCondition::takeDamage
#   (0x95f1b0 -> 0x95f3e8 str w25,[x21] and 0x95f3c8 bl 0x828174 LifeCondition::takeDamage).
# - Infinite Stamina: PlayerInfo::setStamina (0x961afc -> 0x961b20 str s8,[x19,#0xa4]).
# - Infinite Arrows: PauseMenuDataMgr::removeArrow (0xa3c398 -> 0xa3c544 sub w8,w9,w22 -> sub w8,w9,#0).
BW2_INVINCIBLE = [(0x96183c, 0xb9000013, NOP), (0x95f3e8, 0xb90002b9, NOP), (0x95f3c8, 0x97fb236b, NOP)]
BW2_STAMINA = [(0x961b20, 0xbd00a668, NOP)]
BW2_ARROWS = [(0xa3c544, 0x4b160128, 0x51000128)]   # SUB W8, W9, #0: the count is left as it is
# Eight extra high-frequency, zero-save-corruption code cheats for Breath of the Wild NS2 Edition (417ADA05F4C747CD),
# each verified against retail main.elf (.text end 0x16627f0), bw2.bin (10,359 rewritten words) and bw2_runtime_sites.txt:
# 1. Master Sword Never Loses Energy / Instant Recharge (two independent single-word patches — 100% live-patch race-free):
#    - Weapon::calc (0x421584): at 0x421918..0x421920 Weapon::isMasterSword() (vtable+0x6d8) skips non-Master-Sword weapons
#      straight to 0x421b10. Replacing only the redundant second isMasterSword() call at 0x421930 (blr x8) with fmov s8, wzr
#      zeroes the wear scale s8 without ever corrupting x8; x0 holds aligned Weapon* x19 (bit 0 == 0) so 0x421934 tbz jumps
#      to 0x421b10 -> WeaponLifeCondition::setDamageScale(0.0f) (0x42e758 stores 0 into [x20,#0x68]), and even falling through
#      0x421938..0x421b0c is read-only and computes 0.0f * TrueFormBreakRatio == 0.0f. Leaves 0x428b84/0x428b98 untouched.
#    - Player::calc (0x9704a4..0x9704e4): replace Timer::tick bl 0x13cc3a0 at 0x9704c8 on mMasterSwordRecoveryTime
#      ([x19,#0x1e40]) with str wzr, [x0] so an already-depleted Master Sword recharges to full energy on the next frame.
BW2_MASTER_SWORD = [(0x421930, 0xd63f0100, 0x1e2703e8), (0x9704c8, 0x94296fb6, 0xb900001f)]
# 2. Instant Champion Abilities (seven independent single-word patches):
#    - Player::calc (0x970434..0x9704a4): replace Timer::tick bl 0x13cc3a0 with str wzr, [x0] for all four cooldown timers
#      (Revali +0x1e10 @ 0x97044c, Daruk +0x1e1c @ 0x970468, Urbosa +0x1e28 @ 0x970484, Mipha +0x1e34 @ 0x9704a0).
#    - Charge-count decrements: Revali ([x8,#0x1ce4] @ 0x930ab8 sub w9,w9,#1 -> nop), Daruk ([x19,#0x1cec] @ 0x978c70
#      sub w8,w8,#1 -> nop), Urbosa ([x0,#0x1ce8] @ 0x978a9c subs w8,w8,#1 -> subs w8,w8,#0, preserving flags for b.gt).
BW2_CHAMPION_ABILITIES = [
    (0x97044c, 0x94296fd5, 0xb900001f), (0x970468, 0x94296fce, 0xb900001f),
    (0x970484, 0x94296fc7, 0xb900001f), (0x9704a0, 0x94296fc0, 0xb900001f),
    (0x930ab8, 0x51000529, NOP), (0x978c70, 0x51000508, NOP), (0x978a9c, 0x71000508, 0x71000108),
]
# 3. Items & Materials Never Decrease (PauseMenuDataMgr; trashItem 0xa40b2c left intact so manual drop still works):
#    - useItem ("PouchUse" 0xa40cb8): 0xa40dbc subs w8,w8,w22 -> subs w8,w8,#0 (food/elixirs/materials stay >=1).
#    - removeHeldItems (0xa3d0d4, CanStack-guarded): 0xa3d1fc subs w8,w8,#1 -> subs w8,w8,#0 (holding/cooking materials).
#    - addOrRemoveItem ("PouchDeleteFromFlow" 0xa3df48, CanStack-guarded): 0xa3e27c..0xa3e280 sub w25,w8,w28; sub w28,w28,w8
#      -> mov w25,w8; mov w28,wzr (atomic); 0xa3e7ac subs w8,w8,w28 -> subs w8,w8,#0.
#    - removeItems ("PouchUseFromRecipe" 0xa42db8, Great Fairy / dye / recipes, CanStack-guarded): 0xa42fc8
#      ldr w9,[x12,x8,lsl #2] -> mov w9,wzr (deducts 0 and completes loop cleanly).
#    - removeItem ("PouchDelete" 0xa3bec0, Fairy revive etc., CanStack-guarded): write 0xa3c0a0 sub w8,w8,#1 -> nop BEFORE
#      0xa3c010 cmp w8,#2 -> cmp w8,#0 (atomic) so neither forward enable nor reverse disable ever leaves a count-0 item.
BW2_ITEMS_SINGLE = [
    (0xa40dbc, 0x6b160108, 0x71000108), (0xa3d1fc, 0x71000508, 0x71000108),
    (0xa3e7ac, 0x6b1c0108, 0x71000108), (0xa42fc8, 0xb8687989, 0x2a1f03e9),
]
BW2_ITEMS_FLOW_SPLIT = [(0xa3e27c, 0x4b1c0119, 0x2a0803f9), (0xa3e280, 0x4b08039c, 0x2a1f03fc)]
BW2_ITEMS_DELETE = [(0xa3c0a0, 0x51000508, NOP), (0xa3c010, 0x7100091f, 0x7100011f)]
# 4. Rupees Never Decrease (all CurrentRupee debit paths; positive rupee gains remain unchanged in every state):
#    - Shop purchase debit (0xb2ec60): 0xb2ec94 and 0xb2eccc neg w0,w8 -> mov w0,wzr (Kilton Mon 0xb2ecb0 untouched).
#    - EventFlow GameDataAddRupee IsMinus (0x2ac460): 0x2ac4b8 neg w1,w1 -> mov w1,wzr.
#    - EventFlow AddRupee (0xe53a1c): strictly transient-free 5-word atomic sequence (0xe53a70..0xe53a7c written while parked
#      behind 0xe53a70 b 0xe53a84, then 0xe53a6c flipped LAST to tbz w1,#31,0xe53a74; reverse restore flips 0xe53a6c back to
#      bl 0xdf886c FIRST while 0xe53a74..0xe53a7c stay parked behind b 0xe53a84). Positive gains ALWAYS call bl 0xdf886c once
#      in every intermediate state on both enable and disable; negative debits fall through to b 0xe53a84 once active.
BW2_RUPEES_NEG = [(0xb2ec94, 0x4b0803e0, MOV_W0_WZR), (0xb2eccc, 0x4b0803e0, MOV_W0_WZR), (0x2ac4b8, 0x4b0103e1, 0x2a1f03e1)]
BW2_RUPEES_EVENTFLOW = [
    (0xe53a70, 0xf9401268, 0x14000005),               # B 0xe53a84 (parks 0xe53a74..0xe53a7c first; restored last)
    (0xe53a74, 0xb9400100, bl(0xe53a74, 0xdf886c)),   # BL GameData::addS32 (0xdf886c, retail .text)
    (0xe53a78, 0x7100041f, 0xf9401268),               # LDR X8, [X19, #0x20]
    (0xe53a7c, 0x5400004b, 0xb9400100),               # LDR W0, [X8] (feeds 0xe53a80 BL 0xee11b0)
    (0xe53a6c, 0x97fe9380, 0x36f80041),               # TBZ W1, #31, 0xe53a74 (flipped last; restored first)
]
# 5. One-Hit Kill (chosen over Max Inventory Slots, which writes persistent pouch counts into save files):
#    - Weapon attack power calculation (0x426480..0x42685c): 0x4264ec..0x426500 is reached only after isDerived(Player)
#      succeeds (enemies keep s8 = 1.0f). Replace Player::getAttackPowerMultiplier call (0x4264f8..0x4264fc) atomically
#      with movz w8, #0x461c, lsl #16; fmov s8, w8 (9984.0f -> 1-hit kills every enemy including 8000 HP bosses without int32 overflow).
BW2_ONE_HIT_KILL = [(0x4264f8, 0xd63f0100, 0x52a8c388), (0x4264fc, 0x1e204008, 0x1e270108)]
# 6. Move Speed 1.5x (single-word convergence patch):
#    - Player::calcMoveSpeedRate (0x971d8c, 17 Player-only callers across ground/swim/climb; cutscene early-return 1.0f at
#      0x971d94 -> 0x971ee0 stays intact): patch convergence point 0x971ec8 fmul s0,s9,s8 -> fmov s0,#1.5 so states 13/22
#      (0x971e0c) and every terrain/movement branch consistently return 1.5x.
BW2_MOVE_SPEED = [(0x971ec8, 0x1e280920, 0x1e2f1000)]
# 7. Moon Jump (six independent single-word patches in safe enable/reverse-disable order; zero split ADRP+ADD rewrites):
#    - tryJump (0x94a44c): 0x94a4a8 fcmp s0,s1 -> fcmp s0,s0 bypasses in-air coyote-time rejection.
#    - ActionJump::enter (0x916258): fcmp s0,s1 -> fcmp s0,s0 skips coyote-time jump velocity decay so mid-air jumps keep full lift.
#    - tryOpenParaglider (0x94b994, called during Jump/Fall while Player has control): single-word 0x94bacc bl 0x9483a8 ->
#      bl 0x94a44c (tryJump) reuses main.elf's own untouched "ジャンプ" ADRP+ADD at 0x94a570 (respecting JumpButtonChange X/B).
#    - ActionJump air transition (0x94710c): b.pl 0x947128 -> b.pl 0x94711c skips Cucco gliding (0x94d58c) while ascending and
#      branches straight to 0x94711c (tryOpenParaglider -> tryJump).
#    - 0x94ba54 (height check) and 0x94b9b4 (hasParaglider) are NOPed LAST so reverse restore re-enables both checks BEFORE
#      0x94bacc reverts to Paraglider (100% safe even on Great Plateau before obtaining the Paraglider).
BW2_MOON_JUMP = [
    (0x94a4a8, 0x1e212000, 0x1e202000),
    (0x916258, 0x1e212000, 0x1e202000),
    (0x94bacc, 0x97fff237, bl(0x94bacc, 0x94a44c)),
    (0x94710c, 0x540000e5, 0x54000085),
    (0x94ba54, 0x36000428, NOP),
    (0x94b9b4, 0x36000160, NOP),
]
# 8. Freeze Time of Day:
#    - TimeMgr::calc (0x12d20f4, normal overworld progression at 0x12d2828..0x12d28c4): 0x12d283c fmul s8,s8,s0 -> fmov s8,wzr
#      freezes both time-of-day and Blood Moon timer while campfire/inn time-skip ([x19,#0xc0] @ 0x12d22ac) still works.
BW2_FREEZE_TIME = [(0x12d283c, 0x1e200908, 0x1e2703e8)]
BUILDS['bw2'] = dict(
    bid='417ADA05F4C747CD', game='Breath of the Wild Nintendo Switch 2 Edition', define='GAME_BOTW2',
    durability=BOTW2_DURABILITY, invincible=BW2_INVINCIBLE, stamina=BW2_STAMINA, arrows=BW2_ARROWS,
    master_sword=BW2_MASTER_SWORD, champion_abilities=BW2_CHAMPION_ABILITIES,
    items_single=BW2_ITEMS_SINGLE, items_flow_split=BW2_ITEMS_FLOW_SPLIT, items_delete=BW2_ITEMS_DELETE,
    rupees_neg=BW2_RUPEES_NEG, rupees_eventflow=BW2_RUPEES_EVENTFLOW,
    one_hit_kill=BW2_ONE_HIT_KILL, move_speed=BW2_MOVE_SPEED,
    moon_jump=BW2_MOON_JUMP, freeze_time=BW2_FREEZE_TIME,
)

ARMOR_PLACES = 300   # String64Array Pouch.Armor.Content.Name
ARMOR_SETS = [  # the armour each "armour set" cheat adds (actor names)
    ['Armor_1040_Head', 'Armor_1110_Upper', 'Armor_1095_Head', 'Armor_1095_Upper', 'Armor_1095_Lower', 'Armor_061_Head',
     'Armor_061_Upper', 'Armor_061_Lower', 'Armor_098_Head', 'Armor_098_Upper', 'Armor_098_Lower', 'Armor_151_Upper',
     'Armor_120_Head', 'Armor_140_Head', 'Armor_1149_Head', 'Armor_1149_Upper', 'Armor_1149_Lower', 'Armor_1050_Head',
     'Armor_1050_Upper', 'Armor_1050_Lower', 'Armor_1055_Head', 'Armor_1055_Upper', 'Armor_1055_Lower', 'Armor_1070_Head',
     'Armor_1070_Upper', 'Armor_1070_Lower', 'Armor_1145_Head', 'Armor_1145_Upper', 'Armor_1145_Lower'],
    ['Armor_064_Head', 'Armor_064_Upper', 'Armor_064_Lower', 'Armor_067_Head', 'Armor_067_Upper', 'Armor_067_Lower',
     'Armor_073_Head', 'Armor_073_Upper', 'Armor_073_Lower', 'Armor_076_Head', 'Armor_076_Upper', 'Armor_076_Lower',
     'Armor_086_Head', 'Armor_086_Upper', 'Armor_086_Lower', 'Armor_106_Head', 'Armor_106_Upper', 'Armor_106_Lower',
     'Armor_114_Head', 'Armor_114_Upper', 'Armor_114_Lower', 'Armor_229_Head', 'Armor_229_Upper', 'Armor_229_Lower',
     'Armor_090_Head', 'Armor_090_Upper', 'Armor_090_Lower'],
    ['Armor_204_Head', 'Armor_204_Upper', 'Armor_204_Lower', 'Armor_209_Head', 'Armor_209_Upper', 'Armor_209_Lower',
     'Armor_219_Head', 'Armor_219_Upper', 'Armor_219_Lower', 'Armor_214_Head', 'Armor_214_Upper', 'Armor_214_Lower',
     'Armor_234_Head', 'Armor_234_Upper', 'Armor_234_Lower', 'Armor_1100_Head', 'Armor_1100_Upper', 'Armor_1100_Lower',
     'Armor_015_Head', 'Armor_015_Upper', 'Armor_015_Lower', 'Armor_1156_Head', 'Armor_155_Lower', 'Armor_159_Lower',
     'Armor_124_Head', 'Armor_128_Head', 'Armor_136_Head', 'Armor_132_Head'],
    ['Armor_1065_Head', 'Armor_1065_Upper', 'Armor_1065_Lower', 'Armor_1010_Head', 'Armor_1010_Upper', 'Armor_1010_Lower',
     'Armor_1075_Head', 'Armor_1075_Upper', 'Armor_1075_Lower', 'Armor_079_Head', 'Armor_079_Upper', 'Armor_079_Lower',
     'Armor_169_Head', 'Armor_189_Head', 'Armor_193_Head', 'Armor_197_Head', 'Armor_224_Head', 'Armor_1304_Head',
     'Armor_1304_Upper', 'Armor_1304_Lower', 'Armor_171_Head', 'Armor_171_Upper', 'Armor_171_Lower', 'Armor_173_Head',
     'Armor_180_Head', 'Armor_180_Upper', 'Armor_180_Lower', 'Armor_1086_Head'],
    ['Armor_1086_Upper', 'Armor_1086_Lower', 'Armor_160_Head', 'Armor_160_Upper', 'Armor_160_Lower', 'Armor_115_Head',
     'Armor_1150_Upper', 'Armor_022_Head', 'Armor_045_Head', 'Armor_055_Head', 'Armor_056_Head', 'Armor_1076_Head',
     'Armor_1125_Head', 'Armor_178_Head', 'Armor_174_Head', 'Armor_174_Upper', 'Armor_174_Lower', 'Armor_177_Head',
     'Armor_1044_Lower', 'Armor_172_Head', 'Armor_176_Head', 'Armor_175_Upper', 'Armor_1043_Upper', 'Armor_1043_Lower',
     'Armor_1151_Head'],
]
ARMOR_PER_CHEAT = 18   # an add of 18 names is some 935 words: under the 1,024 a cheat may have (Atmosphère's, cheat_vm.h)
ARMOR_SETS = [sum(ARMOR_SETS, [])[k:k + ARMOR_PER_CHEAT] for k in range(0, len(sum(ARMOR_SETS, [])), ARMOR_PER_CHEAT)]


def cheats(at=None):
    """(name, Chinese name, words) in the page's order for one build (BUILDS; 1.4.3 when none); a name without words
    is a heading."""
    at = at or BUILDS['v143']
    if 'durability' in at:
        rows = [('MacNativeGames', 'MacNativeGames 自带', []),
                ('MNG: Equipment Never Wears Out', '武器、弓和盾的耐久不减', patch_atomic(at['durability']))]
        if 'invincible' in at:
            rows.append(('MNG: Invincible (Including Ice Water)', '生命不减（含冰水）', patch(at['invincible'])))
        if 'stamina' in at:
            rows.append(('MNG: Infinite Stamina', '无限耐力', patch(at['stamina'])))
        if 'arrows' in at:
            rows.append(('MNG: Infinite Arrows', '箭矢不减', patch(at['arrows'])))
        if 'master_sword' in at:
            rows.append(('MNG: Master Sword Never Loses Energy', '大师剑不耗能（瞬间充能）', patch(at['master_sword'])))
        if 'champion_abilities' in at:
            rows.append(('MNG: Instant Champion Abilities', '四英杰技能无冷却', patch(at['champion_abilities'])))
        if 'items_single' in at:
            rows.append(('MNG: Items & Materials Never Decrease', '消耗品和素材不减',
                         patch(at['items_single']) + patch_atomic(at['items_flow_split']) + patch_atomic(at['items_delete'])))
        if 'rupees_neg' in at:
            rows.append(('MNG: Rupees Never Decrease', '消费卢比不减',
                         patch(at['rupees_neg']) + patch_atomic(at['rupees_eventflow'])))
        if 'one_hit_kill' in at:
            rows.append(('MNG: One-Hit Kill', '一击必杀', patch_atomic(at['one_hit_kill'])))
        if 'move_speed' in at:
            rows.append(('MNG: Move Speed 1.5x', '移动速度 1.5 倍', patch(at['move_speed'])))
        if 'moon_jump' in at:
            rows.append(('MNG: Moon Jump', '月亮跳（空中无限跳）', patch(at['moon_jump'])))
        if 'freeze_time' in at:
            rows.append(('MNG: Freeze Time of Day', '冻结昼夜时间', patch(at['freeze_time'])))
        return rows
    life_guard = mov(E, F) + load(E, 0x18) + if_regs(8, EQ, E, D)   # the life component belongs to the actor
    rows = [
        ('MacNativeGames', 'MacNativeGames 自带', []),
        ('MNG: Rupees 999999', '卢比 999999', gamedata(at, INT) + add(F, value_at(RUPEE)) + put(4, F, 999999)),
        ('MNG: Max Hearts 40', '心 40 颗', gamedata(at, INT) + add(F, value_at(MAX_LIFE)) + put(4, F, 160) +
         player_part(at, PART_LIFE) + life_guard + load(F, 0x1838) + add(F, 8) + put(4, F, 160) + end() * 2),
        ('MNG: Max Stamina (3 Wheels)', '精力 3 圈', gamedata(at, FLOAT) + add(F, value_at(MAX_STAMINA)) + put(4, F, 0x453B8000)),
        ('MNG: Max Battery', '电池最大', gamedata(at, FLOAT) + add(F, value_at(MAX_ENERGY)) + put(4, F, 0x473B8000)),
        ('MNG: Weapon Slots 20', '武器栏 20 格', gamedata(at, INTARRAY) + load(F, intarray(WEAPON_SLOTS)) + put(4, F, 20)),
        ('MNG: Bow Slots 14', '弓栏 14 格', gamedata(at, INTARRAY) + load(F, intarray(BOW_SLOTS)) + put(4, F, 14)),
        ('MNG: Shield Slots 20', '盾栏 20 格', gamedata(at, INTARRAY) + load(F, intarray(SHIELD_SLOTS)) + put(4, F, 20)),
        ('MNG: All Materials 999', '所有材料 999', fill_stock(at, MATERIALS, 510, 999)),
        ('MNG: All Zonai Devices 999', '所有左纳乌装置 999', fill_stock(at, DEVICES, 60, 999)),
        ('MNG: Attack Up Lv3 (30 min)', '攻击力提升 Lv3（30 分钟）', buff(at, 14, 3)),
        ('MNG: Defense Up Lv3 (30 min)', '防御力提升 Lv3（30 分钟）', buff(at, 26, 3)),
        ('MNG: Current Meal Effect Top Level (30 min)', '当前料理效果升到最高级（30 分钟）', current_buff_top(at)),
        ('MNG: Add Master Sword', '加大师之剑', add_items(at, WEAPON_NAMES, ['Weapon_Sword_070'], 20, WEAPON_SLOTS, WEAPON_LIFE, [40])),
        ('MNG: Add Hylian Shield', '加海利亚之盾', add_items(at, SHIELD_NAMES, ['Weapon_Shield_030'], 20, SHIELD_SLOTS, SHIELD_LIFE, [800])),
        ("MNG: Add Demon King's Bow", '加魔王弓', add_items(at, BOW_NAMES, ['Weapon_Bow_166'], 14, BOW_SLOTS, BOW_LIFE, [42])),
    ]
    for k, names in enumerate(ARMOR_SETS):
        rows.append((f'MNG: Add Armor Set {k + 1}', f'加护甲（第 {k + 1} 组）', add_items(at, ARMOR_NAMES, names, ARMOR_PLACES)))
    rows += [
        ('MNG: Autobuild Without Zonaite', '究极手蓝图不花材料', patch(at['autobuild'])),
        ('MNG: Zonai Devices and Autobuild in Shrines', '神庙里也能用左纳乌装置和蓝图',
         patch(at['shrine']) + gamedata(at, BOOL) + add(F, bool_at(CAPSULE_ALLOWED)) + put(1, F, 1)),
    ]
    return rows


def cheat_text(at=None):
    out = []
    for name, _, words in cheats(at):
        assert len(words) <= 0x400, f'{name}: {len(words)} words, more than a cheat may have (cheat_vm.h CHEAT_MAX_WORDS)'
        out.append(f'[{name}]')
        out += [' '.join(words[i:i + 4]) for i in range(0, len(words), 4)]
        out.append('')
    return '\n'.join(out)


def c_string(s): return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def header():
    """One build's cheats in each app: the NS2 Edition's under GAME_TOTK2 (its own runtime build), Breath of the Wild
    1.9.0's under GAME_BOTW190, Breath of the Wild NS2 Edition's under GAME_BOTW2, 1.4.3's otherwise; the first and the
    last have the same names."""
    lines = ['/* Written by games/totk/scripts/make_mng_cheats.py (where every number comes from is there); do not edit. */',
             '#pragma once', '']
    tk2, botw190, bw2, v143 = BUILDS['tk2'], BUILDS['botw190'], BUILDS['bw2'], BUILDS['v143']
    assert [n for n, _, _ in cheats(tk2)] == [n for n, _, _ in cheats(v143)]
    botw_same = [n for n, _, _ in cheats(bw2)] == [n for n, _, _ in cheats(botw190)]
    for k, at in enumerate((tk2, botw190, bw2, v143)):
        lines += [f'#{"elif" if k else "if"} defined({at["define"]})' if at['define'] else '#else',
                  f'#define MNG_CHEATS_BID "{at["bid"]}"',
                  f"/* MacNativeGames' own cheats for {at['game']}, in the Atmosphère cheat format: the 金手指 page lists them first. */",
                  'static const char mng_cheats_text[] =']
        lines += ['    ' + c_string(l + '\n').replace('\n', '\\n') for l in cheat_text(at).split('\n')]
        lines[-1] += ';'
    lines += ['#endif', '/* Their Chinese names (shown when the UI is Chinese). */',
              'static const struct { const char *name, *zh; } mng_cheat_names_zh[] = {']
    if botw_same:
        lines += [f'#if defined({botw190["define"]}) || defined({bw2["define"]})'] + [f'    {{{c_string(n)}, {c_string(z)}}},' for n, z, _ in cheats(botw190)]
    else:
        lines += [f'#if defined({botw190["define"]})'] + [f'    {{{c_string(n)}, {c_string(z)}}},' for n, z, _ in cheats(botw190)]
        lines += [f'#elif defined({bw2["define"]})'] + [f'    {{{c_string(n)}, {c_string(z)}}},' for n, z, _ in cheats(bw2)]
    lines += ['#else'] + [f'    {{{c_string(n)}, {c_string(z)}}},' for n, z, _ in cheats()] + ['#endif']
    lines += ['};', '']
    return '\n'.join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--text', action='store_true')
    ap.add_argument('--build', choices=sorted(BUILDS), default='v143', help='with --text: whose cheats')
    a = ap.parse_args()
    if a.text:
        sys.stdout.write(cheat_text(BUILDS[a.build]))
        return 0
    want = header()
    if a.check:
        ok = HEADER.exists() and HEADER.read_text() == want
        if not ok: print(f'{HEADER} is not what {Path(__file__).name} writes: run it')
        return 0 if ok else 1
    HEADER.write_text(want)
    print(f'wrote {HEADER}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
