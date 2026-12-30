#!/usr/bin/env python3
# -*- coding: utf-8 -*-
#
# Copyright (C) 2017-2020  The Project X-Ray Authors.
#
# Use of this source code is governed by a ISC-style
# license that can be found in the LICENSE file or at
# https://opensource.org/licenses/ISC
#
# SPDX-License-Identifier: ISC

from __future__ import print_function

import fasm_toolkit.old_fasm as fasm
import argparse
import json
import os
import os.path
import csv
import re
import tempfile

from collections import defaultdict

from prjxray import fasm_assembler, util
from prjxray.db import Database
from prjxray.roi import Roi
from prjxray.util import OpenSafeFile

import sys


def eprint(*args, **kwargs):
    print(*args, file=sys.stderr, **kwargs)


class FASMSyntaxError(SyntaxError):
    pass


def dump_frames_verbose(frames):
    print()
    print("Frames: %d" % len(frames))
    for addr in sorted(frames.keys()):
        words = frames[addr]
        print(
            '0x%08X ' % addr + ', '.join(['0x%08X' % w for w in words]) +
            '...')


def dump_frames_sparse(frames):
    print()
    print("Frames: %d" % len(frames))
    for addr in sorted(frames.keys()):
        words = frames[addr]

        # Skip frames without filled words
        for w in words:
            if w:
                break
        else:
            continue

        print('Frame @ 0x%08X' % addr)
        for i, w in enumerate(words):
            if w:
                print('  % 3d: 0x%08X' % (i, w))


def dump_frm(f, frames):
    '''Write a .frm file given a list of frames, each containing a list of 101 32 bit words'''
    if not frames:
        # --sparse with nothing to set. An empty file is what a failed run
        # leaves behind, and xc7frames2bit refuses it.
        f.write('# no frames\n')
    for addr in sorted(frames.keys()):
        words = frames[addr]
        f.write(
            '0x%08X ' % addr + ','.join(['0x%08X' % w for w in words]) + '\n')


_TILE_XY_RE = re.compile(r"^(.*)_X(\d+)Y(\d+)$")


def add_fabric_tilename_aliases(tile_to_bank, bank_to_tile, db_root, part_data):
    """
    prjxray-db's fabric-level tilegrid.json (<db_root>/<fabric>/tilegrid.json
    -- what nextpnr-xilinx's bbaexport reads, and what tile names in the
    actual FASM output use) can disagree with the package-level
    tilegrid.json / package_pins.csv (what tile_to_bank above is built from)
    about a tile's X coordinate. Same physical tile, two different names.

    Observed on xc7s25csga324-1: RIOB33/RIOI3/IO_INT_INTERFACE_R tiles are
    consistently offset by +12 in X between the two files (e.g. package-level
    "RIOB33_X31Y37" is fabric-level "RIOB33_X43Y37"). Without this, STEPDOWN
    (and any other bank-keyed tile_to_bank.get() lookup) silently skips
    affected tiles, because the FASM tag's fabric-level tile name never
    matches any key we populated from package_pins.csv.

    Rather than hardcode that +12 (which may not hold for every part), cross
    reference the two tilegrid.json files directly: for every fabric-level
    tile sharing a (tile-type prefix, Y-coordinate) with an already-known
    package-level tile whose OWN name isn't itself a valid fabric tile (i.e.
    it's genuinely unresolvable against the fabric-level grid `db` is built
    from), alias/replace it with the fabric-level name.

    This also has to fix up bank_to_tile, not just tile_to_bank: downstream,
    the "walk every tile of an affected bank" step (further down in `run()`)
    looks up each bank_to_tile[bank] entry against `db` (fabric-level) via
    get_iob_sites()/gridinfo_at_tilename() -- a package-only tile name fails
    there with a KeyError, the same underlying mismatch, just hit from the
    other direction.
    """
    fabric = part_data.get("fabric")
    if fabric is None:
        return
    fabric_grid_path = os.path.join(db_root, fabric, "tilegrid.json")
    if not os.path.isfile(fabric_grid_path):
        return
    with OpenSafeFile(fabric_grid_path, "r") as fp:
        fabric_tiles = json.load(fp)
    fabric_tile_set = set(fabric_tiles)

    # Index already-known (package-level) tiles by (prefix, Y).
    by_prefix_y = {}
    for tile in list(tile_to_bank.keys()):
        m = _TILE_XY_RE.match(tile)
        if not m:
            continue
        by_prefix_y.setdefault((m.group(1), m.group(3)), tile)

    added = 0
    replaced = 0
    for fabric_tile in fabric_tiles:
        if fabric_tile in tile_to_bank:
            continue
        m = _TILE_XY_RE.match(fabric_tile)
        if not m:
            continue
        pkg_tile = by_prefix_y.get((m.group(1), m.group(3)))
        if pkg_tile is None:
            continue
        bank = tile_to_bank[pkg_tile]
        tile_to_bank[fabric_tile] = bank
        added += 1
        # If the package-level name isn't itself a real fabric tile, `db`
        # (built from the fabric grid) can't resolve it -- swap it out of
        # bank_to_tile for the fabric-level name so downstream per-tile
        # lookups against `db` succeed.
        if pkg_tile not in fabric_tile_set and pkg_tile in bank_to_tile[bank]:
            bank_to_tile[bank].discard(pkg_tile)
            bank_to_tile[bank].add(fabric_tile)
            replaced += 1
    if added:
        eprint(
            "INFO: added {} fabric/package tile-name alias(es) to "
            "tile_to_bank ({} also replaced in bank_to_tile)"
            .format(added, replaced))


# What Vivado writes on the PUDC_B IOB when the PUDC_B pin is unused, as
# (name, stepdown, PUDC_B site lines, partner site lines). Vivado writes them
# only when it knows the bank's voltage: from a used IO in the same bank, or,
# for a configuration bank, from CONFIG_VOLTAGE. With neither it leaves the
# IOB alone. The standard follows that voltage, so these cover the cases that
# were measured: other bank voltages (upstream saw LVCMOS15 on an xc7k70t)
# need their own entry. On an HR bank the design's STEPDOWN lines tell the
# voltage: an entry whose stepdown is True or False is only taken when the
# design does or doesn't set STEPDOWN in PUDC_B's bank (None: either way).
# pudc_b_features() takes the first entry that fits and whose features all
# exist for the tile type, so each family gets the names of its own database.
PUDC_B_TEMPLATES = (
    # HR bank (IOB33) at 3.3 V: Vivado 2025.2, xc7a35tcpg236-1 with
    # CONFIG_VOLTAGE 3.3 (bank 14), and xc7z010clg400-1 with LVCMOS33 IOs in
    # PUDC_B's bank 34. 2.5 V, which has no STEPDOWN either, wasn't measured.
    (
        "HR, 3.3 V",
        False,
        (
            "{site}.LVCMOS25_LVCMOS33_LVTTL.IN",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_LVCMOS25_LVCMOS33_LVDS_25_LVTTL_SSTL135_SSTL15_TMDS_33.IN_ONLY",
            "{site}.PULLTYPE.PULLUP",
        ),
        ("{partner}.PULLTYPE.PULLDOWN", ),
    ),
    # HR bank (IOB33) at 1.8 V: Vivado 2026.1, bank 14 with LVCMOS18 IOs
    # (cavearr's measurement on #126).
    (
        "HR, 1.8 V",
        True,
        (
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18.IN",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_LVCMOS25_LVCMOS33_LVDS_25_LVTTL_SSTL135_SSTL15_TMDS_33.IN_ONLY",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_SSTL135_SSTL15.STEPDOWN",
            "{site}.PULLTYPE.PULLUP",
        ),
        (
            "{partner}.LVCMOS12_LVCMOS15_LVCMOS18_SSTL135_SSTL15.STEPDOWN",
            "{partner}.PULLTYPE.PULLDOWN",
        ),
    ),
    # HP bank (IOB18), virtex7 xc7vx485tffg1761-2: cross-referenced with a
    # Vivado-built rst_to_led bitstream. Kept first among the HP entries so
    # its output is unchanged wherever its names exist.
    (
        "HP, virtex7",
        None,
        (
            "{site}.LVCMOS12_LVCMOS15.IN",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18.IN",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_LVCMOS25_LVCMOS33_LVDS_25_LVTTL_SSTL135_SSTL15_TMDS_33.IN_ONLY",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_LVCMOS25_LVCMOS33_LVTTL_SSTL135_SSTL15.SLEW.SLOW",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18.SLEW.SLOW",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_SSTL135_SSTL15.STEPDOWN",
            "{site}.PULLTYPE.PULLUP",
        ),
        (
            "{partner}.LVCMOS12_LVCMOS15_LVCMOS18.SLEW.SLOW",
            "{partner}.LVCMOS12_LVCMOS15_LVCMOS18_SSTL135_SSTL15.STEPDOWN",
            "{partner}.PULLTYPE.PULLDOWN",
        ),
    ),
    # HP bank (IOB18) at 1.8 V: Vivado 2026.1, xc7z030fbg676-2 and
    # xc7z035ffg676-2 with LVCMOS18 IOs in PUDC_B's bank 34.
    (
        "HP, 1.8 V",
        None,
        (
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18.IN",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18.SLEW.SLOW",
            "{site}.LVCMOS12_LVCMOS15_LVCMOS18_SSTL12_SSTL135_SSTL15.IN_ONLY",
            "{site}.PULLTYPE.PULLUP",
        ),
        (
            "{partner}.LVCMOS12_LVCMOS15_LVCMOS18.SLEW.SLOW",
            "{partner}.PULLTYPE.PULLDOWN",
        ),
    ),
)


def pudc_b_features(
        known, tile_type, tile, site, partner, partner_used, stepdown):
    """Return (template name, FASM lines) for an unused PUDC_B pin.

    known is the set of feature names of tile_type, segbits and pseudo-pips.
    The partner site's lines are left out when the design uses that site, so
    they can't clash with its own settings. stepdown says whether the design
    sets STEPDOWN in PUDC_B's bank.

    >>> known = {'T.IOB_Y0.LVCMOS25_LVCMOS33_LVTTL.IN',
    ...          'T.IOB_Y0.LVCMOS12_LVCMOS15_LVCMOS18_LVCMOS25_LVCMOS33_LVDS_25_LVTTL_SSTL135_SSTL15_TMDS_33.IN_ONLY',
    ...          'T.IOB_Y0.PULLTYPE.PULLUP', 'T.IOB_Y1.PULLTYPE.PULLDOWN'}
    >>> name, lines = pudc_b_features(
    ...     known, 'T', 'T_X0Y43', 'IOB_Y0', 'IOB_Y1', False, False)
    >>> name, len(lines), lines[-1]
    ('HR, 3.3 V', 4, 'T_X0Y43.IOB_Y1.PULLTYPE.PULLDOWN')
    >>> pudc_b_features(
    ...     known, 'T', 'T_X0Y43', 'IOB_Y0', 'IOB_Y1', True, False)[1][-1]
    'T_X0Y43.IOB_Y0.PULLTYPE.PULLUP'
    >>> pudc_b_features(known, 'T', 'T_X0Y43', 'IOB_Y0', 'IOB_Y1', False, True)
    (None, [])
    >>> pudc_b_features(set(), 'T', 'T_X0Y43', 'IOB_Y0', 'IOB_Y1', False, False)
    (None, [])
    """
    for name, needs_stepdown, site_lines, partner_lines in PUDC_B_TEMPLATES:
        if needs_stepdown is not None and needs_stepdown != stepdown:
            continue
        template = list(site_lines)
        if not partner_used:
            template += list(partner_lines)
        features = [t.format(site=site, partner=partner) for t in template]
        if all('{}.{}'.format(tile_type, f) in known for f in features):
            return name, ['{}.{}'.format(tile, f) for f in features]
    return None, []


_IOB33_TILE_RE = re.compile(r"^[LR]IOB33(_SING)?$")


def add_unbonded_iob33_tiles(db, tile_to_bank, bank_to_tile):
    """Add the IOB33 tiles of each bank that the package doesn't bond out.

    package_pins.csv lists bonded pins only, but Vivado sets STEPDOWN on every
    IOB33 of a bank, bonded or not (#84): with one LVCMOS18 output on
    xc7a35tcpg236-1, all 26 IOB33 tiles of the bank get it, of which
    package_pins.csv has 6 (bank 16) or 11 (bank 35).

    A bank is the IOB33 tiles of one clock region in the IO column next to
    the bank's HCLK_IOI3 anchor tile, which is already in bank_to_tile from
    part.json.
    """
    grid = db.grid()
    by_region = defaultdict(list)
    for tile in grid.tiles():
        gridinfo = grid.gridinfo_at_tilename(tile)
        if gridinfo.clock_region is None or \
                not _IOB33_TILE_RE.match(gridinfo.tile_type):
            continue
        loc = grid.loc_of_tilename(tile)
        by_region[gridinfo.clock_region.name].append((loc.grid_x, tile))

    for bank, tiles in list(bank_to_tile.items()):
        anchors = [t for t in tiles if t.startswith("HCLK_IOI3_")]
        for anchor in anchors:
            gridinfo = grid.gridinfo_at_tilename(anchor)
            if gridinfo.clock_region is None:
                continue
            candidates = by_region.get(gridinfo.clock_region.name, [])
            if not candidates:
                continue
            anchor_x = grid.loc_of_tilename(anchor).grid_x
            column = min(
                {x
                 for x, _ in candidates}, key=lambda x: abs(x - anchor_x))
            for x, tile in candidates:
                if x == column:
                    tiles.add(tile)
                    tile_to_bank.setdefault(tile, bank)


def find_pudc_b(db):
    """ Find PUDC_B pin func in grid, and return the tile and site prefix.

    The PUDC_B pin is a special 7-series pin that controls unused pin pullup.

    If the PUDC_B is unused, it is configured as an input with a PULLUP.

    """
    grid = db.grid()

    pudc_b_tile_site = None
    for tile in grid.tiles():
        gridinfo = grid.gridinfo_at_tilename(tile)

        for site, pin_function in gridinfo.pin_functions.items():
            if 'PUDC_B' in pin_function:
                assert pudc_b_tile_site == None, (
                    pudc_b_tile_site, (tile, site))
                iob_y = int(site[-1]) % 2

                pudc_b_tile_site = (tile, 'IOB_Y{}'.format(iob_y))

    return pudc_b_tile_site


def get_iob_sites(db, tile_name):
    """
    Yields prjxray site names for given IOB tile name
    """
    grid = db.grid()
    gridinfo = grid.gridinfo_at_tilename(tile_name)

    for site in gridinfo.sites:
        site_y = int(site[-1]) % 2
        yield "IOB_Y{}".format(site_y)


def run(
        db_root,
        part,
        filename_in,
        f_out,
        sparse=False,
        roi=None,
        debug=False,
        emit_pudc_b_pullup=False,
        strict=False):
    db = Database(db_root, part)
    assembler = fasm_assembler.FasmAssembler(db, strict=strict)

    set_features = set()

    def feature_callback(feature):
        set_features.add(feature)

    assembler.set_feature_callback(feature_callback)

    # Build mapping of tile to IO bank
    tile_to_bank = {}
    bank_to_tile = defaultdict(lambda: set())

    if part is not None:
        with OpenSafeFile(os.path.join(db_root, part, "package_pins.csv"), "r") as fp:
            reader = csv.DictReader(fp)
            package_pins = [l for l in reader]

        with OpenSafeFile(os.path.join(db_root, part, "part.json"), "r") as fp:
            part_data = json.load(fp)

        # The IO-bank "anchor" tile prefix differs per family. kintex7/artix7
        # use HR-bank IOLOGIC and therefore HCLK_IOI3. virtex7 HP-only parts
        # (e.g. xc7vx485tffg1761-2) use HCLK_IOI. Probe the grid for whichever
        # one actually exists; if neither, skip this bank-anchor altogether
        # rather than queueing a KeyError for downstream lookups.
        for bank, loc in part_data["iobanks"].items():
            for prefix in ("HCLK_IOI3_", "HCLK_IOI_"):
                tile = prefix + loc
                try:
                    db.grid().gridinfo_at_tilename(tile)
                except KeyError:
                    continue
                bank_to_tile[bank].add(tile)
                tile_to_bank[tile] = bank
                break

        for pin in package_pins:
            bank_to_tile[pin["bank"]].add(pin["tile"])
            tile_to_bank[pin["tile"]] = pin["bank"]

        add_fabric_tilename_aliases(tile_to_bank, bank_to_tile, db_root, part_data)
        add_unbonded_iob33_tiles(db, tile_to_bank, bank_to_tile)

    pudc_b_lines = set()
    if emit_pudc_b_pullup:
        pudc_b_in_use = False
        pudc_b_tile_site = find_pudc_b(db)

        def check_for_pudc_b(set_feature):
            feature_callback(set_feature)
            parts = set_feature.feature.split('.')

            if parts[0] == pudc_b_tile_site[0] and parts[
                    1] == pudc_b_tile_site[1]:
                nonlocal pudc_b_in_use
                pudc_b_in_use = True

        if pudc_b_tile_site is not None:
            assembler.set_feature_callback(check_for_pudc_b)

    extra_features = []
    if roi:
        with OpenSafeFile(roi) as f:
            roi_j = json.load(f)
        x1 = roi_j['info']['GRID_X_MIN']
        x2 = roi_j['info']['GRID_X_MAX']
        y1 = roi_j['info']['GRID_Y_MIN']
        y2 = roi_j['info']['GRID_Y_MAX']

        assembler.mark_roi_frames(Roi(db=db, x1=x1, x2=x2, y1=y1, y2=y2))

        if 'required_features' in roi_j:
            extra_features = list(
                fasm.parse_fasm_string('\n'.join(roi_j['required_features'])))

    # Get required extra features for the part
    required_features = db.get_required_fasm_features(part)
    extra_features += list(
        fasm.parse_fasm_string('\n'.join(required_features)))

    assembler.parse_fasm_filename(filename_in, extra_features=extra_features)

    emit_pudc_b = (
        emit_pudc_b_pullup and not pudc_b_in_use
        and pudc_b_tile_site is not None)
    if emit_pudc_b:
        # Vivado writes nothing on the PUDC_B IOB when no IO of its bank is
        # used, unless CONFIG_VOLTAGE gives the bank's voltage. That setting
        # isn't in the FASM, so follow Vivado's default and skip it.
        pudc_b_bank = tile_to_bank.get(pudc_b_tile_site[0])
        if pudc_b_bank is not None and not any(
                f.value != 0 and "IOB" in f.feature.split('.')[0]
                and tile_to_bank.get(f.feature.split('.')[0]) == pudc_b_bank
                for f in set_features):
            eprint(
                "INFO: PUDC_B's bank {} has no used IO, so no PUDC_B "
                "pull-up is written".format(pudc_b_bank))
            emit_pudc_b = False

    if emit_pudc_b:
        # Enable IN-only and PULLUP on the PUDC_B IOB (and the partner site's
        # defaults if the design doesn't use it), with the first template
        # whose features all exist for this tile type.
        missing_features = []
        tile, site = pudc_b_tile_site
        partner = 'IOB_Y1' if site == 'IOB_Y0' else 'IOB_Y0'
        partner_used = any(
            f.value != 0
            and f.feature.startswith('{}.{}.'.format(tile, partner))
            for f in set_features)
        stepdown = pudc_b_bank is not None and any(
            f.value != 0 and "STEPDOWN" in f.feature
            and tile_to_bank.get(f.feature.split('.')[0]) == pudc_b_bank
            for f in set_features)
        tile_type = db.grid().gridinfo_at_tilename(tile).tile_type
        tile_segbits = db.get_tile_segbits(tile_type)
        known = set(tile_segbits.ppips)
        for block_features in tile_segbits.segbits.values():
            known.update(block_features)
        name, pudc_features = pudc_b_features(
            known, tile_type, tile, site, partner, partner_used, stepdown)
        if name is None:
            raise fasm_assembler.FasmLookupError(
                "No PUDC_B template has all of its features in the segbits "
                "of {} (PUDC_B is {}.{})".format(tile_type, tile, site))
        # These lines don't make the PUDC_B sites used for the STEPDOWN pass
        # below, which should still set STEPDOWN on them.
        pudc_b_lines = set(pudc_features)
        for line in fasm.parse_fasm_string('\n'.join(pudc_features)):
            assembler.add_fasm_line(line, missing_features)

        if missing_features:
            raise fasm_assembler.FasmLookupError('\n'.join(missing_features))

    if part is not None:
        # Make a set of all used IOB tiles and sites. Look for the "STEPDOWN"
        # feature. If one is set for an IOB then set it for all other IOBs of
        # the same bank.
        stepdown_tags = defaultdict(lambda: set())
        stepdown_banks = set()
        used_iob_sites = set()

        for set_feature in set_features:
            if set_feature.value == 0 or set_feature.feature in pudc_b_lines:
                continue

            feature = set_feature.feature
            parts = feature.split(".")
            if len(parts) >= 3:
                tile, site, tag = feature.split(".", maxsplit=2)
                if "IOB33" in tile:
                    used_iob_sites.add((
                        tile,
                        site,
                    ))

                # Store STEPDOWN related tags.
                if "STEPDOWN" in tag:
                    bank = tile_to_bank.get(tile)
                    if bank is None:
                        eprint("WARNING: skipping STEPDOWN for unmapped tile:", tile)
                        continue
                    stepdown_banks.add(bank)
                    stepdown_tags[bank].add(tag)

        # Set the feature for unused IOBs, loop over all banks which were
        # observed to have the STEPDOWN feature set.
        missing_features = []

        for bank in stepdown_banks:
            for tile in bank_to_tile[bank]:

                # This is an IOB33 tile. Set the STEPDOWN feature in it but
                # only if it is unused.
                if "IOB33" in tile:
                    for site in get_iob_sites(db, tile):

                        if (tile, site) in used_iob_sites:
                            continue

                        for tag in stepdown_tags[bank]:
                            feature = "{}.{}.{}".format(tile, site, tag)
                            for line in fasm.parse_fasm_string(feature):
                                assembler.add_fasm_line(line, missing_features)

                # On HR-bank parts the bank-anchor tile is HCLK_IOI3 and gets a
                # STEPDOWN feature; on virtex7 HP-only it is HCLK_IOI which has
                # the same STEPDOWN feature in our segbits.
                if "HCLK_IOI3" in tile or tile.startswith("HCLK_IOI_"):
                    feature = "{}.STEPDOWN".format(tile)
                    for line in fasm.parse_fasm_string(feature):
                        assembler.add_fasm_line(line, missing_features)

        if missing_features:
            raise fasm_assembler.FasmLookupError('\n'.join(missing_features))

    frames = assembler.get_frames(sparse=sparse)

    if debug:
        dump_frames_sparse(frames)

    dump_frm(f_out, frames)


def _umask():
    mask = os.umask(0)
    os.umask(mask)
    return mask


def main():
    parser = argparse.ArgumentParser(
        description=
        'Convert FPGA configuration description ("FPGA assembly") into binary frame equivalent'
    )

    util.db_root_arg(parser)
    util.part_arg(parser)
    parser.add_argument(
        '--sparse', action='store_true', help="Don't zero fill all frames")
    parser.add_argument(
        '--roi',
        help="ROI design.json file defining which tiles are within the ROI.")
    parser.add_argument(
        '--emit_pudc_b_pullup',
        help="Emit an IBUF and PULLUP on the PUDC_B pin if unused",
        action='store_true')
    parser.add_argument(
        '--strict',
        action='store_true',
        help="Fail when an aliased tile's feature maps to bits outside the "
        "tile, for example a feature of the site a *_SING tile does not "
        "have, even with XRAY_ALLOW_MISSING_FEATURES=1 (default: warn and "
        "leave the feature out)")
    parser.add_argument(
        '--debug', action='store_true', help="Print debug dump")
    parser.add_argument('fn_in', help='Input FPGA assembly (.fasm) file')
    parser.add_argument(
        'fn_out',
        default=None,
        nargs='?',
        help='Output FPGA frame (.frm) file (default: stdout)')

    args = parser.parse_args()

    # Report errors in the input without a traceback.
    input_errors = (
        fasm_assembler.FasmLookupError,
        fasm_assembler.FasmInconsistentBits,
        fasm_assembler.FasmParseError,
        # A database or part that doesn't exist, or a file missing from it.
        util.DatabaseError,
        OSError,
    )
    try:
        from textx.exceptions import TextXSyntaxError
        input_errors += (TextXSyntaxError, )
    except ImportError:
        pass

    run_args = dict(
        db_root=args.db_root,
        part=args.part,
        filename_in=args.fn_in,
        sparse=args.sparse,
        roi=args.roi,
        debug=args.debug,
        emit_pudc_b_pullup=args.emit_pudc_b_pullup,
        strict=args.strict)

    # Output that is not a plain file (stdout, a symlink such as /dev/stdout,
    # a pipe) is written directly. run() only writes the frames once they
    # are complete, so a failed run writes nothing.
    fn_out = args.fn_out
    if not fn_out or os.path.islink(fn_out) or (os.path.exists(fn_out) and
                                                not os.path.isfile(fn_out)):
        try:
            if fn_out:
                with open(fn_out, 'w') as f:
                    run(**run_args, f_out=f)
            else:
                run(**run_args, f_out=sys.stdout)
        except input_errors as e:
            eprint('fasm2frames: error: {}'.format(e))
            sys.exit(1)
        return

    # Otherwise write to a temporary file next to the output and move it
    # into place only once the frames are complete. A failed run removes the
    # output instead, so that neither a partial .frm nor one from an earlier
    # run is mistaken for its result.
    try:
        fd, tmp_out = tempfile.mkstemp(
            prefix='.' + os.path.basename(fn_out) + '.',
            dir=os.path.dirname(os.path.abspath(fn_out)))
    except OSError as e:
        eprint(
            'fasm2frames: error: can\'t write {}: {}'.format(
                fn_out, e.strerror))
        sys.exit(1)
    try:
        with os.fdopen(fd, 'w') as f:
            run(**run_args, f_out=f)
        os.chmod(tmp_out, 0o666 & ~_umask())
        os.replace(tmp_out, fn_out)
    except BaseException as e:
        os.unlink(tmp_out)
        if os.path.isfile(fn_out):
            os.unlink(fn_out)
        if isinstance(e, input_errors):
            eprint('fasm2frames: error: {}'.format(e))
            sys.exit(1)
        raise


if __name__ == '__main__':
    main()
