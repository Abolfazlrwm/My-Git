# Security Policy

## Trust boundary

MyGit is a local, educational VCS. Use trusted repositories and remotes,
keep independent backups, and use one writer per repository. Commit hooks
are executable programs with the permissions of the current user. Do not
run MyGit on third-party repository metadata as a sandbox or use
`verify-store` as an authenticity check. Content hashes do not establish
who produced a history.

## Reporting a vulnerability

Please do **not** open a public issue for a security vulnerability.

Use GitHub's **private vulnerability reporting**: open this repository's
**Security** tab and choose **Report a vulnerability**. Reports stay
private until you decide to disclose, and no email setup is required on
either side.

## What to include

- A short description of the issue and its impact
- Steps to reproduce (or a minimal proof of concept)
- The version or commit you tested against

## Response expectations

This is a small, single-maintainer project: triage usually happens within
a few days, fixes for confirmed vulnerabilities ship as soon as they are
ready, and coordinated disclosure is welcome.
