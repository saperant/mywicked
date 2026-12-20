vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO saperant/mywicked
    REF "v${VERSION}"
    SHA512 0  # replace with the tarball's SHA512 once the v0.1.0 tag exists (vcpkg prints it)
    HEAD_REF main
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DMW_BUILD_EXAMPLES=OFF
        -DMW_BUILD_TESTS=OFF
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/mywicked)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE" "${SOURCE_PATH}/third_party/htmx/LICENSE")
