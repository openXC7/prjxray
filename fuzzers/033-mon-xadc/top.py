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
import os
import random
random.seed(int(os.getenv("SEED"), 16))
from prjxray import util
from prjxray import verilog
from prjxray.db import Database
import json

# The configuration registers INIT_40..INIT_5F, 16 bits each.
INIT_PARAMS = ['INIT_{:02X}'.format(i) for i in range(0x40, 0x60)]


def gen_sites():
    # The XADC is outside the fuzzers' ROI: take it from the whole grid.
    db = Database(util.get_db_root(), util.get_part())
    grid = db.grid()
    for tile_name in sorted(grid.tiles()):
        loc = grid.loc_of_tilename(tile_name)
        gridinfo = grid.gridinfo_at_loc(loc)
        for site_name, site_type in gridinfo.sites.items():
            if site_type == 'XADC':
                yield site_name


# Every fourth specimen leaves the XADC out, so generate.py can solve IN_USE.
def xadc_present():
    return int(os.getenv("SEEDN")) % 4 != 0


sites = list(gen_sites()) if xadc_present() else []
DUTN = max(len(sites), 1)
DIN_N = DUTN * 32
DOUT_N = DUTN * 8

# The digital inputs, each group connected to the harness or left unconnected
# (Vivado ties an unconnected input to a constant): name, width.
INPUTS = [
    ("DI", 16), ("DADDR", 7), ("DEN", 1), ("DWE", 1), ("RESET", 1),
    ("CONVST", 1)
]

verilog.top_harness(DIN_N, DOUT_N)

f = open('params.jl', 'w')
f.write('module,loc,params\n')
print(
    'module roi(input clk, input [%d:0] din, output [%d:0] dout);' %
    (DIN_N - 1, DOUT_N - 1))

for loci, site in enumerate(sites):

    ports = {
        'clk': 'clk',
        'din': 'din[  %d +: 32]' % (32 * loci, ),
        'dout': 'dout[  %d +: 8]' % (8 * loci, ),
    }

    params = {p: random.randint(0x0000, 0xFFFF) for p in INIT_PARAMS}
    params["IS_DCLK_INVERTED"] = random.randint(0, 1)
    params["IS_CONVSTCLK_INVERTED"] = random.randint(0, 1)
    params["LOC"] = verilog.quote(site)
    convstclk = random.randint(0, 1)
    for name, _ in INPUTS:
        params["CONNECT_" + name] = random.randint(0, 1)

    modname = "my_XADC" if convstclk else "my_XADC_no_convstclk"
    verilog.instance(modname, "inst_%u" % loci, ports, params=params)

    j = {
        'module': modname,
        'i': loci,
        'params': params,
        'CONVSTCLK': convstclk
    }
    f.write('%s\n' % (json.dumps(j)))
    print('')

f.close()
if not sites:
    # roi needs cells: Vivado treats an empty module as a black box and
    # generate.tcl adds the cells of roi to its pblock.
    print('    reg [%d:0] r;' % (DOUT_N - 1))
    print('    always @(posedge clk) r <= din;')
    print('    assign dout = r;')
print(
    '''endmodule

// ---------------------------------------------------------------------
''')

for modname, convstclk in (("my_XADC", "clk"), ("my_XADC_no_convstclk", "")):
    print(
        'module %s (input clk, input [31:0] din, output [7:0] dout);' %
        modname)
    for p in INIT_PARAMS:
        print("    parameter %s = 16'h0000;" % p)
    lsb = 0
    for name, width in INPUTS:
        print("    parameter CONNECT_%s = 0;" % name)
        print(
            "    wire [%d:0] %s_w = CONNECT_%s ? din[%d +: %d] : %d'bz;" %
            (width - 1, name.lower(), name, lsb, width, width))
        lsb += width
    print(
        '''    parameter IS_DCLK_INVERTED = 1'b0;
    parameter IS_CONVSTCLK_INVERTED = 1'b0;
    parameter LOC = "XADC_X0Y0";

    (* KEEP, DONT_TOUCH, LOC=LOC *)
    XADC #(''')
    print(',\n'.join('        .%s(%s)' % (p, p) for p in INIT_PARAMS) + ',')
    print(
        '''        .IS_DCLK_INVERTED(IS_DCLK_INVERTED),
        .IS_CONVSTCLK_INVERTED(IS_CONVSTCLK_INVERTED)
        ) dut (
            .BUSY(),
            .DRDY(),
            .EOC(),
            .EOS(),
            .JTAGBUSY(),
            .JTAGLOCKED(),
            .JTAGMODIFIED(),
            .OT(),
            .DO(),
            .ALM(),
            .CHANNEL(),
            .MUXADDR(),
            .CONVST(convst_w),
            .CONVSTCLK(%s),
            .DCLK(clk),
            .DEN(den_w),
            .DWE(dwe_w),
            .RESET(reset_w),
            .VN(),
            .VP(),
            .DI(di_w),
            .VAUXN(),
            .VAUXP(),
            .DADDR(daddr_w));
endmodule
''' % convstclk)
