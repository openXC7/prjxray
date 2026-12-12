# Copyright (C) 2017-2020  The Project X-Ray Authors.
#
# Use of this source code is governed by a ISC-style
# license that can be found in the LICENSE file or at
# https://opensource.org/licenses/ISC
#
# SPDX-License-Identifier: ISC
# Specimen count. Each specimen is a new random design: from three on
# the rows stop changing (#113). The ?OUTMUX.O5 rows still lack the bit
# they share with F7/F8 on Vivado versions that can't place MUXF7/MUXF8
# here (#114); more specimens don't change that.
N := 3

# A grep regex for SLICEM features to be skipped for SLICELs
SLICEM_FEATURES ?= "DOUTMUX.MC31"

include ../clb_ext.mk

