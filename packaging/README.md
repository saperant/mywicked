# Packaging

Recipes for publishing mywicked to package managers. Nothing here is used by the normal build.

## Releasing a version

1. Bump `project(... VERSION x.y.z)` in `CMakeLists.txt`, `vcpkg.json`,
   `packaging/vcpkg/ports/mywicked/vcpkg.json` and `conanfile.py`.
2. Add the version to `CHANGELOG.md`, merge, then tag: `git tag vX.Y.Z && git push origin vX.Y.Z`.

## vcpkg

`packaging/vcpkg/ports/mywicked` is a ready port. Try it locally as an overlay port:

```sh
vcpkg install mywicked --overlay-ports=packaging/vcpkg/ports
```

The first run fails with the tarball's real SHA512; paste it into `portfile.cmake`. To
publish, open a pull request to [microsoft/vcpkg](https://github.com/microsoft/vcpkg) adding
`ports/mywicked/` and running `vcpkg x-add-version mywicked`, or host your own registry.

## Conan

The recipe is `conanfile.py` at the repository root:

```sh
conan create . --build=missing
```

For ConanCenter, the recipe goes to
[conan-io/conan-center-index](https://github.com/conan-io/conan-center-index) with a
`conandata.yml` pointing at the release tarball.

## CI

The `vcpkg` and `conan` jobs in `.github/workflows/ci.yml` build mywicked through each
package manager from the checked-out sources and run `test_package/` against the result.
The vcpkg job swaps the port's `vcpkg_from_github` for the checkout, since the release
tarball may not exist yet.
