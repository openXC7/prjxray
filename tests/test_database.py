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
""" Tests for db.py, tile.py and tile_segbits.py on the database in tiny_db.

tiny_db has one part with two tiles: TINY_X0Y0, with two sites, three pips and
a few segbits, and an empty NULL tile next to it.
"""
import os.path
import shutil

import pytest

from prjxray.db import Database, get_available_databases
from prjxray.grid_types import BlockType, GridLoc
from prjxray.tile import InPinTiming, OutPinTiming, get_other_wire_from_pip, \
        get_wires
from prjxray.tile_segbits import Bit, PsuedoPipType, parsebit, read_segbits
from prjxray.timing import PvtCorner
from prjxray.util import DatabaseError

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
DB_ROOT = os.path.join(TESTS_DIR, 'tiny_db')
PART = 'xc7tinycsg1-1'


@pytest.fixture
def db():
    return Database(DB_ROOT, PART)


@pytest.fixture
def tile(db):
    return db.get_tile_type('TINY')


@pytest.fixture
def segbits(db):
    return db.get_tile_segbits('TINY')


@pytest.fixture
def bits(db):
    return db.grid().gridinfo_at_tilename('TINY_X0Y0').bits


# db.py


def test_available_databases_have_a_settings_file():
    assert get_available_databases(TESTS_DIR) == {DB_ROOT}


def test_unknown_part():
    with pytest.raises(DatabaseError):
        Database(DB_ROOT, 'xc7missing-1')


def test_tile_and_site_types(db):
    assert set(db.get_tile_types()) == {'TINY', 'NULL'}
    assert set(db.get_site_types()) == {'SLICEL'}
    assert set(db.get_site_type('SLICEL').get_site_pins()) == {'A', 'Q'}


def test_missing_files_of_a_tile_type_are_none(db):
    null = db.tile_types['NULL']
    assert null.tile_type is not None
    assert null.segbits is None
    assert null.block_ram_segbits is None
    assert null.ppips is None
    assert null.mask is None


def test_objects_are_built_once(db):
    assert db.get_tile_type('TINY') is db.get_tile_type('TINY')
    assert db.get_tile_segbits('TINY') is db.get_tile_segbits('TINY')
    assert db.grid() is db.grid()


def test_grid(db):
    grid = db.grid()
    assert set(grid.tiles()) == {'TINY_X0Y0', 'NULL_X1Y0'}
    assert grid.dims() == (0, 1, 0, 0)
    assert grid.tilename_at_loc(GridLoc(1, 0)) == 'NULL_X1Y0'

    info = grid.gridinfo_at_tilename('TINY_X0Y0')
    assert info.tile_type == 'TINY'
    assert (info.clock_region.x, info.clock_region.y) == (0, 1)
    assert info.bits[BlockType.CLB_IO_CLK].base_address == 0x100


def test_tilegrid_in_the_database_root(tmp_path):
    """ Older databases have no tilegrid.json in the fabric directory. """
    old = tmp_path / 'old'
    shutil.copytree(DB_ROOT, str(old))
    (old / 'xc7tiny' / 'tilegrid.json').rename(old / 'tilegrid.json')

    grid = Database(str(old), PART).grid()
    assert set(grid.tiles()) == {'TINY_X0Y0', 'NULL_X1Y0'}


def test_required_features(db):
    assert db.get_required_fasm_features(PART) == {
        'TINY_X0Y0.SLICEL_X0.AFF.ZINI',
        'TINY_X0Y0.OUT.IN',
    }
    assert db.get_required_fasm_features('xc7other-1') == set()


# tile.py


def test_wires(tile):
    assert set(tile.get_wires()) == {'IN', 'OUT', 'LONG', 'FAKE'}
    # The database is in ohms and femtofarads, the library in kiloohms and
    # picofarads
    assert tile.get_wires()['IN'].resistance == pytest.approx(0.02)
    assert tile.get_wires()['IN'].capacitance == pytest.approx(0.004)
    assert tile.get_wires()['OUT'].resistance == 0
    assert tile.get_wires()['OUT'].capacitance == 0


def test_wires_of_an_old_database():
    assert get_wires(['A', 'B']) == {'A': None, 'B': None}


def test_pip(tile):
    pip = tile.get_pip_by_name('TINY.IN->>OUT')
    assert (pip.net_from, pip.net_to) == ('IN', 'OUT')
    assert pip.is_directional
    assert not pip.can_invert
    assert not pip.is_pseudo
    assert not pip.is_pass_transistor

    slow = pip.timing.delays[PvtCorner.SLOW]
    assert (slow.min, slow.max) == (0.3, 0.4)
    assert pip.timing.drive_resistance == pytest.approx(0.5)
    assert pip.timing.internal_capacitance == pytest.approx(0.003)
    assert pip.backward_timing is None


def test_bidirectional_pip(tile):
    pip = tile.get_pip_by_name('TINY.IN<<->>LONG')
    assert not pip.is_directional
    assert pip.can_invert
    assert pip.is_pass_transistor
    assert pip.timing.delays is None
    assert pip.timing.internal_capacitance == 0
    assert pip.backward_timing.drive_resistance == pytest.approx(0.25)


def test_other_wire_of_a_pip(tile):
    pip = tile.get_pip_by_name('TINY.IN->>OUT')
    assert get_other_wire_from_pip(pip, 'IN') == 'OUT'
    assert get_other_wire_from_pip(pip, 'OUT') == 'IN'
    with pytest.raises(AssertionError):
        get_other_wire_from_pip(pip, 'LONG')


def test_site_pin_timing(tile):
    pins = {pin.name: pin for pin in tile.get_sites()[0].site_pins}

    assert pins['A'].wire == 'OUT'
    assert isinstance(pins['A'].timing, InPinTiming)
    assert pins['A'].timing.capacitance == pytest.approx(0.002)

    assert pins['Q'].wire == 'IN'
    assert isinstance(pins['Q'].timing, OutPinTiming)
    assert pins['Q'].timing.drive_resistance == pytest.approx(0.1)

    assert pins['UNCONNECTED'].wire is None
    assert pins['UNCONNECTED'].timing is None


def test_site_pins_without_timing(tile):
    """ A is only a wire name, as in older databases.

    B has no delay and the delay of C is null.
    """
    pins = {pin.name: pin for pin in tile.get_sites()[1].site_pins}
    assert (pins['A'].wire, pins['A'].timing) == ('LONG', None)
    assert (pins['B'].wire, pins['B'].timing) == ('FAKE', None)
    assert (pins['C'].wire, pins['C'].timing) == ('FAKE', None)


def test_wire_info(tile):
    info = tile.get_wire_info('OUT')
    assert info.sites == [('X0Y0', 'A')]
    # The pseudo pip TINY.OUT->FAKE is left out
    assert info.pips == ['TINY.IN->>OUT']


def test_wire_info_with_pseudo_pips(tile):
    info = tile.get_wire_info('OUT', allow_pseudo=True)
    assert set(info.pips) == {'TINY.IN->>OUT', 'TINY.OUT->FAKE'}


def test_instance_sites(db, tile):
    gridinfo = db.grid().gridinfo_at_tilename('TINY_X0Y0')
    sites = list(tile.get_instance_sites(gridinfo))
    assert [(s.name, s.type, s.x, s.y) for s in sites] == [
        ('SLICE_X4Y7', 'SLICEL', 4, 7),
        ('SLICE_X5Y7', 'SLICEM', 5, 7),
    ]


# tile_segbits.py


def test_parsebit():
    assert parsebit('28_05') == Bit(word_column=28, word_bit=5, isset=True)
    assert parsebit('!28_05') == Bit(word_column=28, word_bit=5, isset=False)


def test_segbits_line_without_bits():
    with pytest.raises(AssertionError):
        read_segbits(['TINY.OUT.IN'])


def test_ppips(segbits):
    assert segbits.ppips == {
        'TINY.FAKE.OUT': PsuedoPipType.ALWAYS,
        'TINY.LONG.IN': PsuedoPipType.HINT,
    }


def test_tile_type_without_segbits(db):
    null = db.get_tile_segbits('NULL')
    assert null.segbits == {}
    assert null.ppips == {}


def test_feature_to_bits(segbits, bits):
    """ The tile starts at frame 0x100 and at word 2, which is bit 64. """
    assert list(segbits.feature_to_bits(bits, 'TINY.OUT.IN')) == [
        (BlockType.CLB_IO_CLK, Bit(0x105, 64 + 10, True)),
        (BlockType.CLB_IO_CLK, Bit(0x105, 64 + 11, False)),
    ]


def test_feature_to_bits_with_an_address(segbits, bits):
    feature = 'TINY.SLICEL_X0.ALUT.INIT'
    assert list(segbits.feature_to_bits(bits, feature, 0)) == [
        (BlockType.CLB_IO_CLK, Bit(0x102, 64, True)),
    ]
    assert list(segbits.feature_to_bits(bits, feature, 1)) == [
        (BlockType.CLB_IO_CLK, Bit(0x102, 64 + 1, False)),
        (BlockType.CLB_IO_CLK, Bit(0x102, 64 + 33, True)),
    ]


def test_feature_to_bits_in_block_ram(segbits, bits):
    assert list(segbits.feature_to_bits(bits, 'TINY.RAM.INIT', 7)) == [
        (BlockType.BLOCK_RAM, Bit(0x800000, 40, True)),
    ]


def test_feature_to_bits_of_a_pseudo_pip(segbits, bits):
    assert list(segbits.feature_to_bits(bits, 'TINY.FAKE.OUT')) == []


def test_feature_to_bits_of_an_unknown_feature(segbits, bits):
    with pytest.raises(KeyError):
        list(segbits.feature_to_bits(bits, 'TINY.NOT.THERE'))


def match(segbits, bits, set_bits, **kwargs):
    """ Names of the features that match when only set_bits are set. """
    bitdata = {}
    for frame, bit in set_bits:
        words, bit_idxs = bitdata.setdefault(frame, (set(), set()))
        words.add(bit // 32)
        bit_idxs.add(bit)

    block_type = BlockType.CLB_IO_CLK
    return {
        feature: used
        for used, feature in segbits.match_bitdata(
            block_type, bits[block_type], bitdata, **kwargs)
    }


def test_match_bitdata(segbits, bits):
    """ The match gives the set bits, not the ones that have to be 0. """
    found = match(segbits, bits, [(0x105, 64 + 10)])
    assert found == {'TINY.OUT.IN': ((0x105, 64 + 10), )}


def test_match_bitdata_checks_the_bits_that_have_to_be_0(segbits, bits):
    assert match(segbits, bits, [(0x105, 64 + 10), (0x105, 64 + 11)]) == {}


def test_match_bitdata_filter(segbits, bits):
    found = match(
        segbits,
        bits, [(0x101, 64 + 3), (0x105, 64 + 10)],
        match_filter=lambda block_type, bit: bit.word_column != 5)
    assert set(found) == {'TINY.SLICEL_X0.AFF.ZINI'}


def test_match_bitdata_of_a_missing_block_type(db, bits):
    null = db.get_tile_segbits('NULL')
    assert match(null, bits, [(0x105, 64 + 10)]) == {}
