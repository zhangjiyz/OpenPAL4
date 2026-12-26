# Chapter save application

`ReadGameSaveSnapshot` validates and stages every original archive section before
this adapter mutates a `ChapterHost`. `ApplyChapterSaveGameData`, `ApplyChapterSaveInventory`, and
`ApplyChapterSavePlayers` apply the
existing GameData, Inventory, EquipmentStock and PlayerManager restore owners in
their established order. The host must already own a cold script stack, prepared
players, their `PlayerEquipment`, tutorial state and loaded database catalogs.

The final stage returns the decoded PlayerManager metadata without binding it.
The scene loader still owns world/cache restoration, camera state, the saved
leader position/rotation handoff and PlayerManager Valid words; callers must keep
the original `GameSaveSnapshot` alive until those owners consume the ARENA,
CAM_MGR and Actor-Controller sections. The saved pet-display value is bound
to the dedicated `ChapterHost::pet_show` value; callers must not use
`ChapterHost::pet_stored_source`, which is a pet initialization/source token.
The portrait value remains in the decoded GameData section; this helper does
not map it to a guessed window timer.

`LoadChapterSave` composes these stages through the shared original
`GameSaveReader`, preserving each interleaved RNG transition. If an owner
throws while applying state, retire the cold session before continuing gameplay;
do not resume the partially restored session.

## VK title load failures (#197)

The title list reads only the marker and header. A readable card is not proof
that the rest of the archive can be restored. If loading fails, reopen the
selected slot's page, resume title music and display a single-button warning.
Accept or Back dismisses the warning, never resubmits the request. A retry
requires a fresh Yes/No confirmation. If the list itself cannot be reopened,
the platform message box is the fallback. No save files are changed.

The trace records the slot, exception and stage. For `stage=load`, check
whether `save preflight passed` occurred for that attempt before diagnosing an
apply failure. `stage=media` occurs after successful restore. No original #197
archive is available; this fixes the silent return, not a proven format defect.
Do not bypass version, section, or resource validation.

Regression: `pal4-vulkan-save-point-contract` exercises page/row retention,
modal input and retry. For the full title flow, truncate the body of a **copy**
of a working DAT in a private save root, retaining the marker and header.
Confirm that failure returns to its page, then load an intact neighboring slot.
