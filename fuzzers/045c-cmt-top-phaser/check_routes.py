#!/usr/bin/env python3
# -*- coding: utf-8 -*-
#
# Copyright (C) 2026  The Project X-Ray Authors.
#
# Use of this source code is governed by a ISC-style
# license that can be found in the LICENSE file or at
# https://opensource.org/licenses/ISC
#
# SPDX-License-Identifier: ISC
"""Every forced route took its mux input.

For each specimen, every route of routes.txt has exactly one record in
forced_check.txt (the same net, CMT tile, input and mux), and that record
says ok=1; forced_check.txt has no record of another route. Fails, naming
the specimen and the route, otherwise.

Usage: check_routes.py SPECIMEN_DIR...
"""
import os
import sys


def records(path, fields):
    out = {}
    with open(path) as f:
        for line in f:
            w = line.split()
            if w:
                key = tuple(w[i] for i in fields)
                out.setdefault(key, []).append(w[-1])
    return out


def main(specimens):
    bad = 0
    for s in specimens:
        check = os.path.join(s, "forced_check.txt")
        if not os.path.exists(check):
            print("gate: {}: no forced_check.txt".format(s))
            bad += 1
            continue
        # routes.txt: net bufr ctile src mux hclk n m
        want = records(os.path.join(s, "routes.txt"), (0, 2, 3, 4))
        # forced_check.txt: net ctile src mux status=... ok=0|1
        got = records(check, (0, 1, 2, 3))
        if not want:
            print("gate: {}: no forced routes".format(s))
            bad += 1
        for k, w in want.items():
            if got.get(k, []) != ["ok=1"] * len(w):
                print(
                    "gate: {}: {} did not take its input".format(
                        s, " ".join(k)))
                bad += 1
        for k in got:
            if k not in want:
                print(
                    "gate: {}: {} is not a route of routes.txt".format(
                        s, " ".join(k)))
                bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
