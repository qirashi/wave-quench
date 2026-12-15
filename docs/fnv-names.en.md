# FNV name recovery

[Russian](fnv-names.md) | **English**

Wave Quench uses 32-bit FNV-1 with ASCII lowercase, as in Wwise 2019. A matching ID is a candidate, not proof of the original name.

## Name modes

- **Strict Wwise:** ASCII letters, digits and underscore. The first character must be a letter or underscore.
- **Audio Bus (extended):** also allows a leading digit, spaces, hyphens, parentheses and commas. Examples: `01_vo_crew`, `Master Audio Bus`. This is the library's extended profile, not an exhaustive specification of Wwise Authoring.

The ID calculator and batch search support both modes. Search by ID uses the strict profile. The GUI limits names to 252 characters.

## Recovery methods

- **Search by ID:** search enabled name databases and/or generate candidates using a prefix, suffix, alphabet and length range. The optional plausibility filter excludes double and trailing underscores.
- **Batch search:** combine ordered dictionaries of name fragments and compare against multiple decimal or hexadecimal IDs. In strict mode, a digit may occur inside a fragment. The final name must begin with a letter or underscore. Recovered names must fit the WQN format, which trims outer whitespace.

Search returns up to 1000 matches. Verify candidates against object type and bank context before saving them to `fnv-found.wqn`. Different names may have the same ID; some Wwise objects have IDs not derived from their names.
