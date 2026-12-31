"""Checks against real game and mod files. Run:  python -m unittest -v

Tests skip themselves when the files they need aren't on this PC.
Paths come from settings.json (or auto-detection), like the app.
"""
import glob
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from firekeeper import documents, merge, refdata, workspace  # noqa: E402
from firekeeper.formats import bnd3, dcx, emevd, param, paramdef  # noqa: E402

S = workspace.load_settings()
WS = workspace.Workspace(S)
TARGETS = WS.targets() if S["game_dir"] else {}
PX = paramdef.Paramdex(refdata.paramdex_dir(S["game"]))


def vanilla(target):
    info = TARGETS.get(target)
    return info and info["vanilla"]["path"]


def sources(target):
    return [s for s in TARGETS.get(target, {}).get("sources", [])]


GP = "param/GameParam/GameParam.parambnd.dcx"
EV = "event/common.emevd.dcx"


@unittest.skipUnless(vanilla(GP), "vanilla GameParam not found")
class ParamFormats(unittest.TestCase):
    def test_archive_roundtrip_is_byte_identical(self):
        payload, info = dcx.decompress(documents.read_bytes(vanilla(GP)))
        self.assertEqual(bnd3.BND3.read(payload).write(), payload)
        self.assertEqual(dcx.decompress(dcx.compress(payload, info))[0], payload)

    def test_every_param_rebuilds_with_same_content(self):
        for path in [vanilla(GP)] + [s["path"] for s in sources(GP)]:
            b = documents.ParamBundle(path, paramdex=PX)
            for name in b.names:
                p = b.get(name)
                q = param.Param.read(p.write(), p.row_size)
                self.assertEqual([(r.id, r.name_raw, bytes(r.data)) for r in p.rows],
                                 [(r.id, r.name_raw, bytes(r.data)) for r in q.rows], f"{path}:{name}")

    def test_untouched_bundle_saves_identically(self):
        raw = documents.read_bytes(vanilla(GP))
        b = documents.ParamBundle(vanilla(GP), paramdex=PX)
        self.assertEqual(dcx.decompress(b.to_bytes())[0], dcx.decompress(raw)[0])

    @unittest.skipUnless(PX.available, "Paramdex not imported")
    def test_definitions_match_row_sizes(self):
        b = documents.ParamBundle(vanilla(GP), paramdex=PX)
        for name in b.names:
            p = b.get(name)
            d = PX.get(p.param_type)
            self.assertIsNotNone(d, name)
            self.assertEqual(d.row_size, p.row_size, name)

    @unittest.skipUnless(PX.available, "Paramdex not imported")
    def test_field_write_read_is_lossless(self):
        b = documents.ParamBundle(vanilla(GP), paramdex=PX)
        for name in ("SpEffectParam", "EquipParamWeapon", "NpcParam"):
            p = b.get(name)
            d = PX.get(p.param_type)
            for row in p.rows[:300]:
                buf = bytearray(row.data)
                for f in d.fields:
                    if f.editable:
                        f.write(buf, f.read(buf))
                self.assertEqual(bytes(buf), bytes(row.data), f"{name} row {row.id}")


class EventFormats(unittest.TestCase):
    def test_event_files_roundtrip(self):
        files = []
        for t, info in TARGETS.items():
            if ".emevd" in t:
                files += [s["path"] for s in info["sources"]]
                if info["vanilla"]["path"]:
                    files.append(info["vanilla"]["path"])
        if not files:
            self.skipTest("no event files found")
        for f in files:
            d, _ = dcx.decompress(documents.read_bytes(f))
            m = emevd.EMEVD.read(d)
            m2 = emevd.EMEVD.read(m.write())
            self.assertEqual([e.key() for e in m.events], [e.key() for e in m2.events], f)


class FindingVortexMods(unittest.TestCase):
    """Where the mods are, with a made-up game folder, Vortex folder and settings file."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.game, self.moved, self.usual = (os.path.join(tmp.name, *p) for p in (
            ("game",), ("other drive", "mods"),
            ("appdata", "Vortex", "darksoulsremastered", "mods")))
        for p in (self.game, self.moved, self.usual):
            os.makedirs(p)
        self.settings = os.path.join(tmp.name, "settings.json")
        for p in (mock.patch.dict(os.environ, APPDATA=os.path.join(tmp.name, "appdata")),
                  mock.patch.object(workspace, "SETTINGS_PATH", self.settings)):
            p.start()
            self.addCleanup(p.stop)

    def found(self, saved="", staging=None):
        with open(self.settings, "w", encoding="utf-8") as fh:
            json.dump({"game_dir": self.game, "vortex_mods_dir": saved}, fh)
        if staging:
            with open(os.path.join(self.game, "vortex.deployment.json"), "w", encoding="utf-8") as fh:
                json.dump({"stagingPath": staging, "files": []}, fh)
        return workspace.load_settings()["vortex_mods_dir"]

    def test_moved_folder_is_read_from_the_deployment(self):
        self.assertEqual(self.found(staging=self.moved), self.moved)

    def test_saved_folder_that_is_gone_is_looked_up_again(self):
        self.assertEqual(self.found(saved=self.moved + " gone", staging=self.moved), self.moved)

    def test_saved_folder_that_exists_is_kept(self):
        self.assertEqual(self.found(saved=self.usual, staging=self.moved), self.usual)

    def test_usual_place_without_a_deployment(self):
        self.assertEqual(self.found(), self.usual)

    def test_usual_place_when_the_deployment_is_out_of_date(self):
        self.assertEqual(self.found(staging=self.moved + " gone"), self.usual)


class LineMerge(unittest.TestCase):
    def test_two_mods_appending_keep_both(self):
        base = ["a", "b", "c"]
        out, conflicts = merge._line_merge(base, [("A", ["a", "b", "c", "x"]), ("B", ["a", "b", "c", "y"])])
        self.assertEqual(out, ["a", "b", "c", "x", "y"])
        self.assertEqual(conflicts, [])

    def test_same_line_changed_later_wins(self):
        base = ["a", "b", "c"]
        out, conflicts = merge._line_merge(base, [("A", ["a", "B1", "c"]), ("B", ["a", "B2", "c"])])
        self.assertEqual(out, ["a", "B2", "c"])
        self.assertEqual(len(conflicts), 1)

    def test_separate_edits_both_kept(self):
        base = ["a", "b", "c", "d"]
        out, _ = merge._line_merge(base, [("A", ["A", "b", "c", "d"]), ("B", ["a", "b", "c", "D"])])
        self.assertEqual(out, ["A", "b", "c", "D"])


@unittest.skipUnless(vanilla(GP) and PX.available, "needs vanilla GameParam and Paramdex")
class ParamMerging(unittest.TestCase):
    def _src(self, word):
        for s in sources(GP):
            if word.lower() in s["mod"].lower():
                return (s["mod"], documents.ParamBundle(s["path"], paramdex=PX))
        self.skipTest(f"mod '{word}' not found")

    def test_remerging_your_merge_sources_reproduces_it(self):
        base = documents.ParamBundle(vanilla(GP), paramdex=PX)
        srcs = [self._src("Easy mode"), self._src("buffable"), self._src("Chosti Merge")]
        out, _ = merge.ParamMerge(base, srcs, PX).apply()
        mine = srcs[-1][1]
        for n in mine.names:
            self.assertEqual({r.id: bytes(r.data) for r in mine.get(n).rows},
                             {r.id: bytes(r.data) for r in out.get(n).rows}, n)

    def test_weapon_mods_merge_field_by_field(self):
        base = documents.ParamBundle(vanilla(GP), paramdex=PX)
        pm = merge.ParamMerge(base, [self._src("buffable"), self._src("Fist Power")], PX)
        self.assertEqual(pm.conflicts(), [])


@unittest.skipUnless(vanilla(EV), "vanilla common.emevd not found")
class EventMerging(unittest.TestCase):
    def _src(self, word):
        for s in sources(EV):
            if word.lower() in s["mod"].lower():
                return (s["mod"], documents.EventFile(s["path"]))
        self.skipTest(f"mod '{word}' not found")

    def test_detects_and_fixes_unstarted_event(self):
        base = documents.EventFile(vanilla(EV))
        em = merge.EventMerge(base, [self._src("Easy mode"), self._src("Better Bonfire")])
        merged = em._apply()
        self.assertIn(51321000, [x[0] for x in em.uninitialized(merged)])
        fixed, _ = em.apply(restore_inits=[51321000])
        self.assertEqual(em.uninitialized(fixed), [])


if __name__ == "__main__":
    unittest.main()


FIRELINK_MSB = os.path.join(S["game_dir"] or "", "map", "MapStudio", "m10_02_00_00.msb")


@unittest.skipUnless(S["game_dir"] and os.path.exists(FIRELINK_MSB), "Firelink Shrine map file not found")
class TestCompassMarkers(unittest.TestCase):
    def test_firelink_bonfire(self):
        from firekeeper.formats import msb
        bonfires = [p for p in msb.read_parts(FIRELINK_MSB) if p.model == "o0200"]
        self.assertTrue(bonfires)
        # Where the player stood at the Firelink bonfire in the compass test (within 1 m).
        x, y, z = bonfires[0].position
        self.assertLess(abs(x + 51.4) + abs(y + 60.6) + abs(z - 55.0), 3.0)

    def test_marker_list(self):
        from firekeeper import compass
        markers = compass.bonfires(__import__("pathlib").Path(S["game_dir"]))
        self.assertGreater(len(markers), 40)

    def test_character_panel_files(self):
        import tempfile, pathlib
        from firekeeper import compass
        data = compass.GameData(pathlib.Path(S["game_dir"]))
        with tempfile.TemporaryDirectory() as tmp:
            fx, eq = pathlib.Path(tmp, "fx.tsv"), pathlib.Path(tmp, "eq.tsv")
            self.assertGreater(compass.write_effects(data, fx), 500)
            self.assertIn("\tHavel's Ring", eq.read_text(encoding="utf-8") if compass.write_equipment(data, eq) else "")
            self.assertIn("125000\t-1", fx.read_text(encoding="utf-8"))  # the merge's effect: no icon

    def test_minimap_file(self):
        import tempfile, pathlib
        from firekeeper import compass
        data = compass.GameData(pathlib.Path(S["game_dir"]))
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp, "mm.bin")
            cells, floors = compass.write_minimap(data, path)
            back = compass.read_minimap(path)
        self.assertEqual(len(back["cells"]), cells)
        self.assertEqual(sum(len(f) for f in back["cells"].values()), floors)
        self.assertIn("m10_02", back["maps"])
        # Where the player stood at the Firelink bonfire in the compass test: a Firelink floor within 1 m.
        here = back["cells"].get((-52, 54), [])
        self.assertTrue(any(m == "m10_02" and abs(h + 60.6) < 1.0 for h, m in here), here)
        # Firelink Shrine and Undead Burg load together (connect collisions).
        i, j = back["maps"].index("m10_01"), back["maps"].index("m10_02")
        self.assertIn((i, j), back["links"])

    def test_all_kinds(self):
        from firekeeper import compass
        markers = compass.all_markers(__import__("pathlib").Path(S["game_dir"]))
        kinds = {k for k, *_ in markers}
        self.assertTrue({"bonfire", "boss", "npc", "merchant", "item", "entrance"} <= kinds)
        self.assertIn(("merchant", "Andre of Astora"), {(k, n) for k, n, *_ in markers})
        names = {n for _, n, *_ in markers}
        # Boss bars come from the map scripts, NPC names from NpcParam, items from ItemLotParam.
        self.assertIn("Bell Gargoyle", names)
        self.assertIn("Andre of Astora", names)
        self.assertTrue(any(n.startswith("Fog gate (") for n in names))



BURG_COLLISIONS = os.path.join(S["game_dir"] or "", "map", "m10_01_00_00", "h10_01_00_00.hkxbhd")


@unittest.skipUnless(S["game_dir"] and os.path.exists(BURG_COLLISIONS), "Undead Burg collision files not found")
class TestCollisions(unittest.TestCase):
    def test_hkx_reader(self):
        from firekeeper.formats import hkx
        collisions = hkx.map_collisions(os.path.dirname(BURG_COLLISIONS))
        self.assertGreater(len(collisions), 100)
        meshes = collisions["h1000B1"]          # an Undead Parish collision (MSB part h1000B1, offset ~0)
        self.assertTrue(meshes)
        for vertices, triangles in meshes:
            self.assertTrue(triangles)
            self.assertTrue(all(max(t) < len(vertices) for t in triangles))
        points = [v for vertices, _ in meshes for v in vertices]
        lo = [min(p[k] for p in points) for k in range(3)]
        hi = [max(p[k] for p in points) for k in range(3)]
        # Its shape sits by the Burg / Parish transition, in the shared world space.
        self.assertTrue(10 < lo[0] < hi[0] < 36 and 5 < lo[1] < hi[1] < 20 and -35 < lo[2] < hi[2] < -10)

    def test_entrances_from_collisions(self):
        import math
        from pathlib import Path
        from firekeeper import compass
        markers = compass.collision_entrances(compass.GameData(Path(S["game_dir"])))
        self.assertGreater(len(markers), 60)
        names = [n for _, n, *_ in markers]
        # Areas the approximate method could not place.
        for area in ("Anor Londo", "The Great Hollow", "Oolacile Township", "Royal Wood"):
            self.assertTrue(any(n.startswith(area + " (from ") for n in names), area)

        def near(name, spot, metres):
            return any(n == name and math.dist(p, spot) < metres for _, n, _, p in markers)
        self.assertTrue(near("Undead Parish (from Undead Burg)", (12, 5, -34), 15))
        self.assertTrue(near("Demon Ruins (from Quelaag's Domain)", (130, -245, 130), 15))
        # Maps that overlap in space without being loaded together don't make entrances.
        self.assertFalse(any(n.startswith("Kiln of the First Flame (from Tomb") for n in names))


class EntrancePairs(unittest.TestCase):
    def test_both_sides_become_one(self):
        from firekeeper import compass
        out = compass.merge_entrance_pairs([
            ("entrance", "Sen's Fortress (from Undead Parish)", "m15_00", (88.3, 14.6, 113.9)),
            ("entrance", "Undead Parish (from Sen's Fortress)", "m10_01", (88.2, 15.1, 113.7)),
            ("entrance", "Royal Wood (from Sanctuary Garden)", "m12_01", (976.6, -302.1, 635.5)),
            ("entrance", "Undead Parish (from Sen's Fortress)", "m10_01", (300.0, 15.0, 113.0))])  # too far: kept
        self.assertEqual([n for _, n, _, _ in out], ["Sen's Fortress / Undead Parish", "Royal Wood (from Sanctuary Garden)",
                                                   "Undead Parish (from Sen's Fortress)"])
        self.assertAlmostEqual(out[0][3][1], 14.85)


class NavigationFormats(unittest.TestCase):
    """The game's navmesh files (FINDINGS "File formats" NVM / MCP / MCG) and the route smoothing."""

    def test_nvm_roundtrip(self):
        import struct
        from firekeeper.formats import nvm
        verts = [(0, 0, 0), (1, 0, 0), (0, 0, 1), (1, 0, 1)]
        tris = [(0, 2, 1, -1, 1, -1, 0), (1, 2, 3, 0, -1, -1, 0x40000000)]
        head = struct.pack("<8I", 1, 4, 0x80, 2, 0x80 + 48, 0, 0, 0).ljust(0x80, b"\0")
        data = head + b"".join(struct.pack("<3f", *v) for v in verts) + b"".join(struct.pack("<3I3iI", *t) for t in tris)
        mesh = nvm.read_nvm(data)
        self.assertEqual(mesh.triangles, [(0, 2, 1), (1, 2, 3)])
        self.assertEqual(mesh.neighbours[1], (0, -1, -1))
        self.assertEqual(mesh.flags[1], 0x40000000)

    def test_mcp_and_mcg(self):
        import struct
        from firekeeper.formats import nvm
        mcp = struct.pack("<4I", 2, 0, 1, 0x14) + struct.pack("<I", 7) + bytes([0, 0, 1, 10]) + \
            struct.pack("<3I6f", 0, 1, 0x10, 0, 0, 0, 1, 1, 1)
        rooms = nvm.read_mcp(mcp)
        self.assertEqual((rooms[0].map_id, rooms[0].neighbours, rooms[0].box_max), ("m10_01_00_00", [7], (1, 1, 1)))
        # one node, one edge: node 0 with neighbour 0 / edge 0; edge 0 -> 0 with triangle lists [3] and [4]
        lists = struct.pack("<4I", 0, 0, 3, 4)  # at 0x18: node list, edge list, triangles a, triangles b
        mcg = struct.pack("<6I", 1, 0, 1, 0x18 + 16, 1, 0x18 + 16 + 0x20) + lists + \
            struct.pack("<I3fII", 1, 5, 6, 7, 0x18, 0x1C) + b"\0" * 8 + \
            struct.pack("<7I", 0, 1, 0x20, 0, 1, 0x24, 2) + bytes([0, 0, 1, 10]) + struct.pack("<f", 12.5)
        g = nvm.read_mcg(mcg)
        self.assertEqual(g.nodes[0].position, (5, 6, 7))
        e = g.edges[0]
        self.assertEqual((e.triangles_a, e.triangles_b, e.room, e.cost), ([3], [4], 2, 12.5))

    def test_funnel_turns_corners(self):
        from firekeeper.route import _funnel
        straight = [((0, 0, 0), (0, 0, 0))] + [((-1, 0, z), (1, 0, z)) for z in range(1, 10)] + [((0, 0, 10), (0, 0, 10))]
        self.assertEqual(_funnel(straight), [(0, 0, 0), (0, 0, 10)])
        for sign in (1, -1):
            turn = [((0, 0, 0), (0, 0, 0))] + [((-1, 0, z), (1, 0, z)) for z in range(1, 5)] + \
                [((sign, 0, 5), (sign, 0, 7))] + [((sign * x, 0, 5), (sign * x, 0, 7)) for x in range(2, 8)] + \
                [((sign * 8, 0, 6), (sign * 8, 0, 6))]
            self.assertEqual(_funnel(turn), [(0, 0, 0), (sign, 0, 5), (sign * 8, 0, 6)])
