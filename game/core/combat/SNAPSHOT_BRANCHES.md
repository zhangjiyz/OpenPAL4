# Combat skill snapshot branches

Original callback `0x581380` (function 9134) tests whether the copied
recipient's active skill list contains the requested mutex ID, then executes
the corresponding nonzero skill branch on that snapshot. Snapshot capture
therefore retains mutex IDs from both permanent and timed skills. An invalid
skill record uses the original default mutex ID of `-1`.

`combat_skill_snapshot_property_tests.cpp` exercises both branch choices,
the absent branch, and recipient direction. `combat_skill_execution_tests.cpp`
also exercises preview with fixtures derived from original skill 7242. One
fixture uses the reported ID 17184, which is synthetic and is not a record
in the examined original database. The report alone does not establish why its
record carried that ID.

The original 7242 absent-mutex branch can continue through 17047 to 17100
(function 9127). For a copied receiver, 9127 retains both random checks and
the stat adjustment on failure. Its successful-condition virtual call uses the
snapshot vtable's native no-op at `0x4b0330`, not the live actor notification.
The matching-mutex branch goes through 17046 (9131), removing the listed
records only from the snapshot while retaining empty slots. The preview tests
exercise both branches with and without original poison skill 17006.
Run these contract targets after rebuilding all snapshot consumers; snapshot
state is an internal C++ type and old object files must not be mixed with the
new definition.
