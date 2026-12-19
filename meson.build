project('ColorBalance', 'cpp',
  default_options : ['buildtype=release', 'b_ndebug=if-release', 'cpp_std=c++17'],
  meson_version : '>=0.64.0',
  version : '0.8'
)

# One plugin file for AviSynth+ (AvisynthPluginInit3) and VapourSynth API 4
# (VapourSynthPluginInit2). The headers of both hosts are part of the repository.
incs = include_directories('.', 'vapoursynth', 'src')

cxx = meson.get_compiler('cpp')
if cxx.get_argument_syntax() == 'msvc'
  add_project_arguments('/fp:precise', '/D_CRT_SECURE_NO_WARNINGS', language : 'cpp')
else
  add_project_arguments('-Wall', '-ffp-contract=off', language : 'cpp')
endif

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

host_sources = ['src/cb_core.cpp']
host_args = []
if get_option('hosts') != 'vs'
  host_sources += 'src/cb_avs.cpp'
else
  host_args += '-DCB_ENABLE_AVS=0'
endif
if get_option('hosts') != 'avs'
  host_sources += 'src/cb_vs.cpp'
else
  host_args += '-DCB_ENABLE_VS=0'
endif

shared_module('ColorBalance', host_sources,
  include_directories : incs,
  cpp_args : host_args,
  install : true,
  install_dir : install_dir,
  gnu_symbol_visibility : 'hidden',
  kwargs : module_kwargs
)
