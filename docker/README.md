# Docker

You may find the Docker images useful (or you may not).

## [andy5995/rmw](https://hub.docker.com/repository/docker/andy5995/rmw)

Image contains a build of rmw in '/usr/bin'. You can try it out inside the
container if you like.

    docker pull andy5995/rmw:latest (latest git revision)
    docker pull andy5995/rmw:0.10.0 (latest release)

## Fil-C build environment

[Fil-C](https://fil-c.org) is a C compiler that stops a program when it makes
a memory error. `Dockerfile-build-env_filc` has the compiler and the libraries
needed to build rmw with it (amd64 only). From the top of the source tree:

    docker pull andy5995/rmw:build-env-filc
    docker run --rm -it -v "$PWD":/rmw:ro andy5995/rmw:build-env-filc

To build the image yourself instead of pulling it:

    docker build --load -t andy5995/rmw:build-env-filc -f docker/Dockerfile-build-env_filc .

Inside the container:

    cp -r /rmw /tmp/rmw
    meson setup /tmp/build /tmp/rmw -Db_sanitize=none
    meson test -C /tmp/build

With Fil-C 0.687, purging stops with an error in `fts_read()`. The error is in
Fil-C's C library, so the tests that purge files fail.

Credits:

* The base image is from [mbacarella](https://github.com/mbacarella/fil-c-image).
* Fil-C, and the changes that let GLib work with it, are from the
  [Fil-C project](https://github.com/pizlonator/fil-c).
