# Copyright (C) 2017-2020  The Project X-Ray Authors.
#
# Use of this source code is governed by a ISC-style
# license that can be found in the LICENSE file or at
# https://opensource.org/licenses/ISC
#
# SPDX-License-Identifier: ISC
# read/write width is relatively slow to resolve
# Even slower with multi bit masks...
N := 30
include ../fuzzer.mk

# The XADC tile is MONITOR_BOT, MONITOR_BOT_FUJI2 (kintex7) or
# MONITOR_BOT_PELE1 (zynq7): one of them per part.
MONITOR_TILE = $(patsubst segdata_%.txt,%,$(notdir $(firstword $(wildcard build/specimen_*/segdata_monitor_bot*.txt))))

database: build/segbits_monitor_bot.db

build/segbits_monitor_bot.rdb: $(SPECIMENS_OK)
	${XRAY_SEGMATCH} -o build/segbits_monitor_bot.rdb $$(find -name 'segdata_monitor_bot*.txt')

build/segbits_monitor_bot.db: build/segbits_monitor_bot.rdb
	${XRAY_DBFIXUP} --db-root build --zero-db bits.dbf \
		--seg-fn-in build/segbits_monitor_bot.rdb \
		--seg-fn-out build/segbits_monitor_bot.db

pushdb:
	${XRAY_MERGEDB} $(MONITOR_TILE) build/segbits_monitor_bot.db

.PHONY: database pushdb
