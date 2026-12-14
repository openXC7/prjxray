# Copyright (C) 2017-2020  The Project X-Ray Authors.
#
# Use of this source code is governed by a ISC-style
# license that can be found in the LICENSE file or at
# https://opensource.org/licenses/ISC
#
# SPDX-License-Identifier: ISC
# Specimen count. Each specimen is a new random design (#113). The rows
# don't settle: the ?OUTMUX.O5 rows lack the bit they share with F7/F8
# on Vivado versions that can't place MUXF7/MUXF8 here (#114), and which
# of them differ from the database changes with the specimen count (7 at
# three and five specimens, 8 at ten, on 2025.2 and 2026.1). Revisit
# the count once #114 is fixed.
N := 3

# A grep regex for SLICEM features to be skipped for SLICELs
SLICEM_FEATURES ?= "DOUTMUX.MC31"

include ../clb_ext.mk

