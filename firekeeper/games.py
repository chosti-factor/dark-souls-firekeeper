"""Game profiles: everything that differs between FromSoftware titles lives here.

Only Dark Souls Remastered is implemented. The other profiles record what each
game needs so support can be added without reshaping the app:

  * where params live (loose .parambnd.dcx vs encrypted regulation.bin)
  * archive format (BND3 vs BND4), compression (DFLT / KRAK / ZSTD)
  * param and event layouts (32-bit vs 64-bit offsets)
  * which Paramdex / EMEDF reference folder to use, and Vortex's game id
"""
import glob
import os
from dataclasses import dataclass, field


@dataclass
class GameProfile:
    id: str
    name: str
    supported: bool
    paramdex: str                 # folder name under data/paramdex
    emedf: str                    # file name under data/emedf
    vortex_id: str
    steam_folder: str
    param_files: list             # glob patterns, relative to game/mod root
    event_files: list
    notes: list = field(default_factory=list)

    def find_param_files(self, root):
        return _find(root, self.param_files)

    def find_event_files(self, root):
        return _find(root, self.event_files)


def _find(root, patterns):
    out = []
    for pat in patterns:
        out += glob.glob(os.path.join(root, pat), recursive=True)
    return sorted(set(os.path.normpath(p) for p in out))


GAMES = {
    "DS1R": GameProfile(
        id="DS1R", name="Dark Souls Remastered", supported=True,
        paramdex="DS1R", emedf="ds1-common.emedf.json",
        vortex_id="darksoulsremastered", steam_folder="DARK SOULS REMASTERED",
        param_files=["**/param/GameParam/*.parambnd.dcx*", "**/param/DrawParam/*.parambnd.dcx*"],
        event_files=["**/event/*.emevd.dcx*"],
    ),
    "DS2S": GameProfile(
        id="DS2S", name="Dark Souls II: Scholar of the First Sin", supported=False,
        paramdex="DS2S", emedf="ds2scholar-common.emedf.json",
        vortex_id="darksouls2", steam_folder="Dark Souls II Scholar of the First Sin",
        param_files=["**/Param/*.parambnd*", "**/enc_regulation.bnd.dcx"],
        event_files=["**/event/*.emevd*"],
        notes=["Params ship in enc_regulation.bnd.dcx (encrypted BND4) or as loose files via ModEngine.",
               "Needs: BND4 reader/writer, DS2 regulation decryption.",
               "DS2 has no EMEVD in the usual sense; event merging may not apply."],
    ),
    "DS3": GameProfile(
        id="DS3", name="Dark Souls III", supported=False,
        paramdex="DS3", emedf="ds3-common.emedf.json",
        vortex_id="darksouls3", steam_folder="DARK SOULS III",
        param_files=["**/Data0.bdt"],
        event_files=["**/event/*.emevd.dcx"],
        notes=["Params ship in Data0.bdt: an AES-encrypted BND4 of DFLT-compressed params.",
               "Needs: AES decrypt/encrypt (key is public in SoulsFormats), BND4, 64-bit PARAM, 64-bit EMEVD."],
    ),
    "ER": GameProfile(
        id="ER", name="Elden Ring", supported=False,
        paramdex="ER", emedf="er-common.emedf.json",
        vortex_id="eldenring", steam_folder="ELDEN RING",
        param_files=["**/regulation.bin"],
        event_files=["**/event/*.emevd.dcx"],
        notes=["Params ship in regulation.bin: AES-encrypted, DCX KRAK (Oodle) or ZSTD compressed BND4.",
               "Needs: AES, Oodle via the game's oo2core DLL (or ZSTD), BND4, 64-bit PARAM with paramdef versions.",
               "Event scripts are 64-bit EMEVD and use DCX KRAK."],
    ),
}


def get(game_id):
    return GAMES[game_id]
