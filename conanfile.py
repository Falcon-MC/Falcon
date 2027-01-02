from conan import ConanFile
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout


class FalconConan(ConanFile):
    name = "falcon"
    settings = "os", "compiler", "build_type", "arch"

    default_options = {
        "openssl/*:shared": False,
        "zlib/*:shared": False,
        "snappy/*:shared": False,
    }

    def requirements(self):
        self.requires("openssl/3.5.10")
        self.requires("zlib/1.3.1")
        self.requires("entt/3.16.0")
        self.requires("snappy/1.2.1")
        self.requires("stb/cci.20240531")
        self.requires("libyaml/0.2.5")
        self.requires("tomlplusplus/3.4.0")

    def layout(self):
        cmake_layout(self)

    def generate(self):
        deps = CMakeDeps(self)
        deps.generate()
        tc = CMakeToolchain(self, generator="Ninja")
        tc.variables["FALCON_USE_CONAN"] = True
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()
