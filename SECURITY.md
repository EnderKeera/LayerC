# Security policy

## Report a vulnerability

Report it privately through GitHub:
[open a private vulnerability report](https://github.com/EnderKeera/LayerC/security/advisories/new).
Please don't open a public issue, pull request or desktop evidence report for
it.

Include what you can of the following:

- the LayerC version, how you installed it, and the operating system;
- what an attacker needs, and what they gain;
- the steps, or a disposable profile or bundle, that show the problem.

Remove personal profiles, account names and screenshots you don't want to
share. Reports are handled by one maintainer as time allows, so there is no
guaranteed response time. The advisory is published with the fix, and credits
you unless you ask otherwise.

## Supported versions

Fixes go into the newest release. Older releases and previews don't receive
separate fixes.

## What counts

Examples of security problems in LayerC:

- a profile, bundle, image or control message that runs code, writes outside
  LayerC's own storage, or gives another user control of the daemon;
- an update that `layerc.exe` accepts without a valid signature, or a way to
  replace the installed programs through it;
- LayerC blocking, changing, recording or sending input, or using the network,
  beyond what the [README guarantees](README.md#non-negotiable-guarantees)
  allow.

A game or anti-cheat product objecting to an overlay is not a vulnerability;
open an ordinary issue for that.
