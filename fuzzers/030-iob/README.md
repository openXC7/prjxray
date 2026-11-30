# IOB Fuzzer


## DIFF_TERM

The `IBUFDS` instances set `DIFF_TERM` at random.  For `LVDS_25`, the only HR
IOSTANDARD with the internal 100 ohm termination, the fuzzer derives
`IOB_Y0.LVDS_25.DIFF_TERM`.  Its bits are also `LVDS_25` output `DRIVE` bits,
so `process_rdb.py`:

- drops them from the bits that `IN_ONLY` clears (an input with `DIFF_TERM` is
  still an input only);
- has `DIFF_TERM` clear the `LVDS_25` `OUT` bits, so an `LVDS_25` output does
  not read as `DIFF_TERM`.
