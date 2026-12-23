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
import sys, re
import os
import glob
import hashlib


def bytehex(x):
    return ''.join('{:02x}'.format(x) for x in x)


def wc_for_iteration(todo_dir, fni):
    with open("%s/%u_all.txt" % (todo_dir, fni), "rb") as f:
        return sum(1 for _ in f)


def check_made_progress(todo_dir, max_iter, min_progress):
    """ Returns true if minimum progress is being made. """
    if max_iter == 1:
        return True

    prev_iteration = wc_for_iteration(todo_dir, max_iter - 1)
    cur_iteration = wc_for_iteration(todo_dir, max_iter)

    made_progress = prev_iteration - cur_iteration > min_progress
    if not made_progress:
        print(
            "Between iteration {} and iteration {} only {} pips were solved.  Terminating iteration."
            .format(max_iter - 1, max_iter, prev_iteration - cur_iteration))

    return made_progress


def print_todo(todo_dir, max_iter):
    """ Prints the entries that are still unsolved, so CI logs show them. """
    fn = "%s/%u_all.txt" % (todo_dir, max_iter)
    with open(fn, 'r') as f:
        lines = f.readlines()
    print("Remaining TODO entries in %s (%u lines):" % (fn, len(lines)))
    for l in lines:
        print("  " + l.rstrip())


def check_stalled(
        todo_dir, max_iter, min_progress_failure, min_progress_timeout):
    """ Returns true if the TODO list shrank by less than min_progress_failure
    entries over the last min_progress_timeout iterations. """
    if min_progress_failure is None or max_iter <= min_progress_timeout:
        return False

    old_iter = max_iter - min_progress_timeout
    left = wc_for_iteration(todo_dir, max_iter)
    solved = wc_for_iteration(todo_dir, old_iter) - left
    # An empty list is finished, not stalled
    if left == 0 or solved >= min_progress_failure:
        return False

    print(
        "ERROR: stalled, only {} entries solved between iteration {} and iteration {} (need {})"
        .format(solved, old_iter, max_iter, min_progress_failure))
    return True


def fail_stalled(todo_dir, max_iter):
    with open("%s/stalled" % todo_dir, "w") as _f:
        pass
    print_todo(todo_dir, max_iter)
    sys.exit(2)


def run(
        todo_dir,
        min_iters=None,
        min_progress=None,
        timeout_iters=None,
        max_iters=None,
        zero_entries=None,
        zero_entries_filter=".*",
        min_progress_failure=None,
        min_progress_timeout=None,
        verbose=False):
    timeout_fn = "%s/timeout" % todo_dir
    stalled_fn = "%s/stalled" % todo_dir
    # make clean removes todo dir, but helps debugging
    for fn in (timeout_fn, stalled_fn):
        if os.path.exists(fn):
            print("WARNING: removing %s" % fn)
            os.remove(fn)

    alls = glob.glob("%s/*_all.txt" % todo_dir)
    max_iter = 0
    for fn in alls:
        n = int(re.match(r".*/([0-9]*)_all.txt", fn).group(1))
        max_iter = max(max_iter, n)

    if max_iter == 0:
        print("Incomplete: no iters")
        sys.exit(1)

    verbose and print("Max iter: %u, need: %s" % (max_iter, min_iters))

    # Don't allow early termination if below min_iters
    if min_iters is not None and max_iter < min_iters:
        print("Incomplete: not enough iters")
        sys.exit(1)

    # Force early termination if at or above max_iters.
    if max_iters is not None and max_iter >= max_iters:
        print(
            "Complete: reached max iters (want %u, got %u)" %
            (max_iters, max_iter))
        sys.exit(0)

    # Mark timeout if above timeout_iters
    if timeout_iters is not None and max_iter > timeout_iters:
        print("ERROR: timeout (max %u, got %u)" % (timeout_iters, max_iter))
        with open(timeout_fn, "w") as _f:
            pass
        print_todo(todo_dir, max_iter)
        sys.exit(1)

    # Check if zero entries criteria is not met.
    if zero_entries:
        filt = re.compile(zero_entries_filter)
        count = 0
        fn = "%s/%u_all.txt" % (todo_dir, max_iter)
        with open(fn, 'r') as f:
            for l in f:
                if filt.search(l):
                    count += 1

        if count > 0:
            print("%s: %s lines" % (fn, count))
            print(
                "Incomplete: need zero entries (used filter: {})".format(
                    repr(zero_entries_filter)))
            if check_stalled(todo_dir, max_iter, min_progress_failure,
                             min_progress_timeout):
                fail_stalled(todo_dir, max_iter)
            sys.exit(1)
        else:
            # If there are zero entries, check if min_progress criteria is in
            # affect. If so, that becomes the new termination condition.
            if min_progress is None:
                print(
                    "No unfiltered entries, done (used filter: {})!".format(
                        repr(zero_entries_filter)))
                sys.exit(0)
            else:
                # Even if there are 0 unfiltered entries, fuzzer may still be
                # making progress with filtered entries.
                print(
                    "No unfiltered entries (used filter: {}), checking if progress is being made"
                    .format(repr(zero_entries_filter)))

    # Check for a stall first, because too little progress below is a success.
    # With zero_entries only filtered entries are left here, which is fine.
    if not zero_entries and check_stalled(
            todo_dir, max_iter, min_progress_failure, min_progress_timeout):
        fail_stalled(todo_dir, max_iter)

    # Check if minimum progress was achieved, continue iteration if so.
    if min_progress is not None and not check_made_progress(todo_dir, max_iter,
                                                            min_progress):
        sys.exit(0)

    print("No exit criteria met, keep going!")
    sys.exit(1)


def main():
    import argparse

    parser = argparse.ArgumentParser(
        description=
        "Check int_loop completion. Exits 0 on done, 1 if more loops are needed, 2 on a stall or bad arguments"
    )

    parser.add_argument('--verbose', action='store_true', help='')
    parser.add_argument('--todo-dir', default="build/todo", help='')
    parser.add_argument(
        '--min-iters', default=None, help='Minimum total number of iterations')
    parser.add_argument(
        '--min-progress',
        default=None,
        help=
        'Minimum amount of process between iterations.  If less progress is made, terminates immediately.'
    )
    parser.add_argument(
        '--timeout-iters',
        default=None,
        help='Max number of entries before creating todo/timeout')
    parser.add_argument(
        '--max-iters',
        default=None,
        help='Max number of entries before declaring success')
    parser.add_argument(
        '--zero-entries',
        action="store_true",
        help='Must be no unsolved entries in latest')
    parser.add_argument(
        '--zero-entries-filter',
        default=".*",
        help=
        'When zero-entries is supplied, this filter is used to filter pips used for counting against zero entries termination condition.'
    )
    parser.add_argument(
        '--min-progress-failure',
        type=int,
        default=None,
        help=
        'Fail (create todo/stalled) if fewer than this many entries were solved over the last --min-progress-timeout iterations'
    )
    parser.add_argument(
        '--min-progress-timeout',
        type=int,
        default=None,
        help='Number of iterations that --min-progress-failure looks back over'
    )
    args = parser.parse_args()

    if (args.min_progress_failure is None) != (args.min_progress_timeout is
                                               None):
        parser.error(
            '--min-progress-failure and --min-progress-timeout must be used together'
        )
    if args.min_progress_timeout is not None and args.min_progress_timeout < 1:
        parser.error('--min-progress-timeout must be at least 1')

    def zint(x):
        return None if x is None else int(x)

    run(
        todo_dir=args.todo_dir,
        min_iters=zint(args.min_iters),
        min_progress=zint(args.min_progress),
        timeout_iters=zint(args.timeout_iters),
        max_iters=zint(args.max_iters),
        zero_entries=args.zero_entries,
        zero_entries_filter=args.zero_entries_filter,
        min_progress_failure=args.min_progress_failure,
        min_progress_timeout=args.min_progress_timeout,
        verbose=args.verbose)


if __name__ == '__main__':
    main()
