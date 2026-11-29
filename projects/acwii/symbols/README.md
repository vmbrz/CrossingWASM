# City Folk PAL function symbols

`RUUP01/symbols.txt` (main.dol) and `RUUP01/rels/*.txt` (each REL, section-relative) come from the
City Folk PC recompilation, [rob646464/city-folk-recompiled](https://github.com/rob646464/city-folk-recompiled)
(`config/RUUP01`), licensed under the GNU GPL v3 like this project. They give the exact start of
every function, which the translator needs; `symbols_map.py` checks the SHA-1 of your main.dol and
each REL against the hashes recorded in these files before using them.
