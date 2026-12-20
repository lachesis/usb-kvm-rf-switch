# Privacy and secret review

Review date: 2026-12-20

## Scope

The review covered tracked source and documentation, the new user-message
archive, recording metadata, and local material excluded by `.gitignore`.
No high-confidence private keys, API tokens, AWS keys, GitHub tokens, Slack
tokens, or Google API keys were found in the tracked source or message archive.
A broader scan of 9,496 text files found only PEM parser label constants in
`reference/Momentum-Apps/totp/lib/wolfssl/wolfcrypt/src/asn.c`; these are parser
strings, not embedded key material. The `reference/` directory is ignored.

## Findings and actions

| Item | Finding | Action |
|---|---|---|
| `captures/hackrf_info.txt` | Contains the HackRF serial number and firmware details | Removed from the tracked tree; retained locally under `captures/` and ignored |
| Recording JSON/CSV sidecars | Recording metadata rather than source code | Moved to `captures/` and removed from the tracked tree |
| Raw decoder timing output | Log-like packet/timing data | Removed from the tracked tree; retained locally |
| `user-messages.txt` | 77 personal messages with local paths and device names; no detected keys, tokens, email addresses, MAC addresses, or SIM identities | Kept local and added to `.gitignore`; review manually before any publication |
| `inspiration/NoModem/private/board_mac` | Device MAC address | Remains local under the ignored `inspiration/` directory |
| `inspiration/NoModem/private/lab_cell/` | Lab-cell configuration, tables, and PRACH data | Remains local and ignored; treat as private RF lab information |
| `inspiration/NoModem/private/sim/profile.txt` | Contents are all zeros, consistent with example data rather than a real SIM credential | Remains local and ignored |
| `inspiration/NoModem/private/privacy_terms.txt` | Privacy canary material | Remains local and ignored |
| OpenCode `opencode.db` | Outside the project; contains account and credential tables | Used only to export message text; **do not publish this database** |
| Git author metadata | The initial commit contains the author's name and email address | Review before pushing publicly |

## History hygiene

The original commit `82adbc7` contained `hackrf_info.txt` and recording
metadata. On 2026-12-20, Git was reinitialized from the reviewed working tree
so those paths would not enter the new public history. The previous Git
directory was moved to `/tmp/opencode/usb-radio-git-history-82adbc7` as a local
backup. **That backup also contains the serial number and must not be published
or shared.** Delete it securely when it is no longer needed.

The new repository contains only the reviewed source, tests, tools, and selected
analysis reports. Recording metadata and `user-messages.txt` remain local and
ignored. Verify `git log --all` and the staged file list before any public push.

## Export tool

`tools/export_user_messages.py` reads the local OpenCode session database and
writes only ordinary user messages and answers recorded through the `question`
tool. It excludes assistant messages, tool outputs, compaction records, and
background notifications. The database itself is not part of this repository.
