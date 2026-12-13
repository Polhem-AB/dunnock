# Security

## Reporting a vulnerability

Report a vulnerability privately through GitHub: on the repository's **Security** tab, choose **Report a
vulnerability**. Do not open a public issue for it.

Give the version (`dunnock.build_info()` or `dunnock_build_info()`), the platform, and an input that shows the
problem, if you have one. We confirm the report and keep you informed until a fix is released.

## Scope

`dunnock_compute` reads a binary buffer that may come from an untrusted source. A crash, hang, memory error or unbounded
memory use on any buffer is a vulnerability: the engine must return a status code instead. The Python package
writes that buffer itself and checks its inputs first; a way around those checks is also in scope.

## Supported versions

Fixes go into the latest release. Older major versions get no fixes.
