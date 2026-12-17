"""Reference data imported from tools you already have installed.

Firekeeper does not ship other projects' data files. Instead it copies them once
from your own installs into data/ (kept out of git):

  * Paramdex (param field definitions, descriptions, row names) from
    DSMapStudio or Smithbox:  <tool>/Assets/Paramdex/<GAME>/
  * EMEDF (event instruction definitions) from DarkScript3:
    <DarkScript3>/Resources/<game>-common.emedf.json

After importing, those tools are no longer needed by Firekeeper.
"""
import os
import shutil

from . import games

from .paths import USER_ROOT as APP_ROOT
DATA = os.path.join(APP_ROOT, "data")


def paramdex_dir(game_id):
    return os.path.join(DATA, "paramdex", games.get(game_id).paramdex)


def emedf_path(game_id):
    return os.path.join(DATA, "emedf", games.get(game_id).emedf)


def status(game_id):
    return {
        "paramdex": os.path.isdir(os.path.join(paramdex_dir(game_id), "Defs")),
        "emedf": os.path.isfile(emedf_path(game_id)),
        "paramdex_path": paramdex_dir(game_id),
        "emedf_path": emedf_path(game_id),
    }


def _find_paramdex(tool_dir, game):
    for cand in [os.path.join(tool_dir, "Assets", "Paramdex", game.paramdex),
                 os.path.join(tool_dir, "Paramdex", game.paramdex),
                 os.path.join(tool_dir, game.paramdex)]:
        if os.path.isdir(os.path.join(cand, "Defs")):
            return cand
    return None


def _find_emedf(tool_dir, game):
    for cand in [os.path.join(tool_dir, "Resources", game.emedf),
                 os.path.join(tool_dir, game.emedf)]:
        if os.path.isfile(cand):
            return cand
    return None


def import_from(game_id, paramdex_tool=None, emedf_tool=None):
    """Copy reference data. Returns a list of human-readable results."""
    game = games.get(game_id)
    done = []
    if paramdex_tool:
        src = _find_paramdex(paramdex_tool, game)
        if not src:
            raise FileNotFoundError(f"No Paramdex/{game.paramdex}/Defs folder found under {paramdex_tool}")
        dst = paramdex_dir(game_id)
        if os.path.isdir(dst):
            shutil.rmtree(dst)
        shutil.copytree(src, dst)
        done.append(f"Paramdex for {game.name} imported from {src}")
    if emedf_tool:
        src = _find_emedf(emedf_tool, game)
        if not src:
            raise FileNotFoundError(f"No {game.emedf} found under {emedf_tool}")
        os.makedirs(os.path.dirname(emedf_path(game_id)), exist_ok=True)
        shutil.copy2(src, emedf_path(game_id))
        done.append(f"Event instruction definitions imported from {src}")
    return done
