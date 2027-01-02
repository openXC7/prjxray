# XADC Fuzzer

Solves the `XADC` site of the `MONITOR_BOT` tile:

- `XADC.IN_USE`: every fourth specimen leaves the XADC out.
- `XADC.INIT_40` .. `XADC.INIT_5F`: the 32 configuration registers, 16 bits
  each, all random.
- `XADC.ZINV_DCLK`, `XADC.ZINV_CONVSTCLK`: set when the pin's inverter is
  bypassed.  `DCLK` is always connected and follows `IS_DCLK_INVERTED`.
  `CONVSTCLK` is connected or not: an unconnected `CONVSTCLK` reads 1, so
  Vivado inverts it unless the design sets `IS_CONVSTCLK_INVERTED`, and the
  bit follows connected XOR inverted.

The digital inputs (`DI`, `DADDR`, `DEN`, `DWE`, `RESET`, `CONVST`) are
connected or left unconnected at random.

The XADC is outside the ROI: the site comes from the whole grid, and the
tilegrid already has the `MONITOR_BOT` frames.  These frames are shared with
the `INT_L` column next to it and with a `HCLK_L` row, whose bits the routing
of the XADC's nets sets in every specimen; the bitfilter drops the bits that
the `INT_L` and `HCLK_L` databases already explain.

The `MONITOR_BOT` site pin pips (`ppips_monitor_bot.db`) come from
`071-ppips`.
