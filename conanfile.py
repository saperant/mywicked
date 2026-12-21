from conan import ConanFile
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout
from conan.tools.files import copy
import os


class MywickedConan(ConanFile):
    name = "mywicked"
    version = "0.1.0"
    license = "0BSD"
    url = "https://github.com/saperant/mywicked"
    description = "A web UI for your C++ program: immediate-mode widgets rendered as HTML over HTTP + htmx"
    topics = ("web", "ui", "gui", "htmx", "immediate-mode", "embedded")
    settings = "os", "arch", "compiler", "build_type"
    options = {"shared": [True, False], "fPIC": [True, False]}
    default_options = {"shared": False, "fPIC": True}
    exports_sources = ("CMakeLists.txt", "LICENSE", "cmake/*", "include/*", "src/*",
                       "third_party/*", "web/*", "examples/*", "tests/*")

    def config_options(self):
        if self.settings.os == "Windows":
            del self.options.fPIC

    def requirements(self):
        self.requires("cpp-httplib/[>=0.18.3]")

    def layout(self):
        cmake_layout(self)

    def generate(self):
        CMakeDeps(self).generate()
        tc = CMakeToolchain(self)
        tc.variables["MW_BUILD_EXAMPLES"] = False
        tc.variables["MW_BUILD_TESTS"] = False
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        copy(self, "LICENSE", self.source_folder, os.path.join(self.package_folder, "licenses"))
        copy(self, "LICENSE", os.path.join(self.source_folder, "third_party", "htmx"),
             os.path.join(self.package_folder, "licenses", "htmx"))
        CMake(self).install()

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "mywicked")
        # mywicked_add_wasm_module(), included by find_package(mywicked) like the CMake config does.
        self.cpp_info.set_property("cmake_build_modules", [os.path.join("lib", "cmake", "mywicked", "MywickedWasm.cmake")])
        self.cpp_info.builddirs = [os.path.join("lib", "cmake", "mywicked")]
        core = self.cpp_info.components["core"]
        core.set_property("cmake_target_name", "mywicked::core")
        core.libs = ["mw_core"]
        server = self.cpp_info.components["server"]
        server.set_property("cmake_target_name", "mywicked::server")
        server.libs = ["mw_server"]
        server.requires = ["core", "cpp-httplib::cpp-httplib"]
        if self.settings.os in ("Linux", "FreeBSD"):
            server.system_libs = ["pthread"]
