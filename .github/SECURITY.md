# Security policy

## Supported versions

Every merge to `main` is a release, and only the newest release is supported.
A fix ships as a new version; older versions are not patched. `specgen
--version` prints the version and the commit it was built from.

## Reporting a vulnerability

Report it privately. On this repository's **Security** tab, choose **Report a
vulnerability**. Please do not open a public issue for something you believe
is a vulnerability.

A useful report says:

- the version (`specgen --version`) and how it was installed: the release
  archive, the `beman-specgen` wheel, or a build from source;
- the command line, and the smallest header that shows the problem;
- what happens, and what an attacker gains from it.

specgen is maintained by one person. Reports are read and answered on a best
effort basis, with no fixed response time and no bounty. A confirmed
vulnerability is fixed in a new release and described in a published advisory,
with credit to the reporter unless they ask otherwise.

## What is in scope

- `specgen` and `split_inline`, as built from this repository.
- The release archive and the `beman-specgen` wheel, and the workflows that
  build and publish them.

specgen parses the headers it is given with Clang, using the compile flags it
is given, and writes the files it is asked to write. A crash, a hang, or wrong
output on an unusual header is an ordinary bug: please open an issue. It is a
vulnerability when a header, a docblock, or an IR file can make specgen do
something its caller did not ask for, such as write outside the output it was
given or run a command.

## Verifying a release

The files of a GitHub release carry a build provenance attestation that ties
them to the workflow run and commit that produced them. To check a download:

```sh
gh attestation verify specgen-manylinux_2_34_x86_64.tar.xz --repo steve-downey/specgen
```

It exits 0, printing nothing when its output is not a terminal, if the file is
the one the release workflow built, and fails otherwise. The release also
carries the archive's SHA-256 beside it.

The wheel on PyPI is published by the same workflow run, through PyPI's trusted
publishing, with no long-lived token.
