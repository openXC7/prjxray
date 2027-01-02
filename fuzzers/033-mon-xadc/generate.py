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

import json

import os
import re

from prjxray.segmaker import Segmaker
from prjxray import util
from prjxray import verilog
from prjxray.db import Database
from prjxray.grid_types import BlockType

INIT_PARAMS = ['INIT_{:02X}'.format(i) for i in range(0x40, 0x60)]


def known_bits(tile_type):
    """ The bits of the database features of a tile type, as (frame, bit). """
    path = os.path.join(
        util.get_db_root(), 'segbits_{}.db'.format(tile_type.lower()))
    bits = set()
    if not os.path.exists(path):
        return bits
    with open(path) as f:
        for l in f:
            for b in l.split()[1:]:
                m = re.match(r'^!?(\d+)_(\d+)$', b)
                if m:
                    bits.add((int(m.group(1)), int(m.group(2))))
    return bits


def make_bitfilter():
    """ The XADC tile (MONITOR_BOT) shares its frames with the interconnect column next to it
    (INT_L) and with a clock row (HCLK_L): the routing of the XADC's nets sets
    their bits in every specimen.  Drop the bits those tiles' databases already
    explain. """
    grid = Database(util.get_db_root(), util.get_part()).grid()
    tiles = {t: grid.gridinfo_at_tilename(t) for t in grid.tiles()}
    # MONITOR_BOT, MONITOR_BOT_FUJI2 or MONITOR_BOT_PELE1 by family.
    monitor = [g for g in tiles.values() if 'XADC' in g.sites.values()]
    assert len(monitor) == 1
    base = monitor[0].bits[BlockType.CLB_IO_CLK].base_address
    words = {}
    for g in tiles.values():
        b = g.bits.get(BlockType.CLB_IO_CLK)
        if g is monitor[0] or b is None:
            continue
        if b.base_address != base:
            continue
        known = known_bits(g.tile_type)
        for w in range(b.offset, b.offset + b.words):
            words[w] = (b.offset, known)

    def bitfilter(frame, bit):
        w = bit // 32
        if w not in words:
            return True
        offset, known = words[w]
        return (frame, bit - 32 * offset) not in known

    return bitfilter


def run():

    segmk = Segmaker("design.bits")

    print("Loading tags")
    f = open('params.jl', 'r')
    f.readline()
    design = [json.loads(l) for l in f]

    # The specimens without an XADC (see top.py) give IN_USE its zeros; the
    # site is the only XADC of the part.
    if not design:
        segmk.add_site_tag("XADC_X0Y0", "IN_USE", 0)

    for j in design:
        ps = j['params']
        site = verilog.unquote(ps['LOC'])
        segmk.add_site_tag(site, "IN_USE", 1)

        for param in INIT_PARAMS:
            for i in range(16):
                segmk.add_site_tag(
                    site, '%s[%u]' % (param, i), (ps[param] >> i) & 1)

        # ZINV set: the pin's inverter is bypassed.  An unconnected
        # CONVSTCLK reads 1, so Vivado inverts it unless the design asks for
        # IS_CONVSTCLK_INVERTED: the bit follows connected XOR inverted.
        segmk.add_site_tag(site, "ZINV_DCLK", 1 ^ ps["IS_DCLK_INVERTED"])
        segmk.add_site_tag(
            site, "ZINV_CONVSTCLK",
            j['CONVSTCLK'] ^ ps["IS_CONVSTCLK_INVERTED"])

    segmk.compile(bitfilter=make_bitfilter())
    segmk.write()


run()
