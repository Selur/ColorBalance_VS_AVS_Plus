project('ColorBalance', 'cpp',
  default_options : ['buildtype=release', 'b_ndebug=if-release', 'cpp_std=c++17'],
  meson_version : '>=0.64.0',
  version : '0.9'
)

# One plugin file for AviSynth+ (AvisynthPluginInit3) and VapourSynth API 4
# (VapourSynthPluginInit2). The headers of both hosts are part of the repository.
incs = include_directories('.', 'vapoursynth', 'src')

cxx = meson.get_compiler('cpp')
cpu = host_machine.cpu_family()
msvc = cxx.get_argument_syntax() == 'msvc'

# The float math of the lightness preservation has to give the same result in
# the scalar code and in every SIMD kernel: no fused multiply-add, strict IEEE.
if msvc
  add_project_arguments('/fp:precise', '/D_CRT_SECURE_NO_WARNINGS', language : 'cpp')
else
  add_project_arguments('-Wall', '-ffp-contract=off', language : 'cpp')
endif

core_sources = ['src/cb_core.cpp', 'src/cb_simd.cpp']
simd_libs = []

if cpu == 'x86_64'
  # Each level is its own static library so that only its kernels are built
  # with the wider instruction set; the level is picked at run time.
  simd_libs += static_library('cb_avx', 'src/cb_x86_avx.cpp',
    include_directories : incs,
    cpp_args : msvc ? ['/arch:AVX'] : ['-mavx'],
    gnu_symbol_visibility : 'hidden')
  simd_libs += static_library('cb_avx2', 'src/cb_x86_avx2.cpp',
    include_directories : incs,
    cpp_args : msvc ? ['/arch:AVX2'] : ['-mavx2'],
    gnu_symbol_visibility : 'hidden')
elif cpu == 'aarch64'
  core_sources += 'src/cb_neon.cpp'
endif

core = static_library('cb_core', core_sources,
  include_directories : incs,
  link_with : simd_libs,
  gnu_symbol_visibility : 'hidden')

# VapourSynth only autoloads *.dylib on macOS, while Meson defaults to *.so for modules.
module_kwargs = {}
if host_machine.system() == 'darwin'
  module_kwargs += {'name_suffix' : 'dylib'}
endif

if get_option('python_package')
  # Same layout as the VapourSynth PyPI package autoloads from: site-packages/vapoursynth/plugins
  py = import('python').find_installation(pure : false)
  install_dir = join_paths(py.get_install_dir(), 'vapoursynth', 'plugins')
else
  install_dir = join_paths(get_option('prefix'), get_option('libdir'), 'vapoursynth')
endif

hosts = get_option('hosts')
if host_machine.system() == 'windows' and cpu == 'aarch64'
  # The AviSynth+ 3.7.5 headers in this repository reject MSVC and clang-cl
  # on Windows ARM (avs/config.h), so only the VapourSynth entry is built.
  if hosts == 'avs'
    error('The AviSynth+ headers do not support Windows ARM64; use -Dhosts=vs')
  elif hosts == 'both'
    message('Windows ARM64: building the VapourSynth entry only')
    hosts = 'vs'
  endif
endif

host_sources = []
host_args = []
if hosts != 'vs'
  host_sources += 'src/cb_avs.cpp'
else
  host_args += '-DCB_ENABLE_AVS=0'
endif
if hosts != 'avs'
  host_sources += 'src/cb_vs.cpp'
else
  host_args += '-DCB_ENABLE_VS=0'
endif

shared_module('ColorBalance', host_sources,
  include_directories : incs,
  cpp_args : host_args,
  link_with : core,
  install : true,
  install_dir : install_dir,
  gnu_symbol_visibility : 'hidden',
  kwargs : module_kwargs
)

# Host-independent check: every SIMD level against the scalar code.
test_core = executable('test_core', 'test/test_core.cpp',
  include_directories : incs,
  link_with : core)
test('core', test_core)
