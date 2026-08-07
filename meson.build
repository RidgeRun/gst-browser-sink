# Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary

project(
    'gst-rr-browser-sink',
    'c',
    version: '0.2.1',
    default_options: [
        'warning_level=3',
        'buildtype=release',
    ],
    license: 'AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary',
    license_files: ['LICENSE', 'LICENSE.RidgeRun'],
    meson_version: '>=1.6.0',
)

subdir('.rrsdk')

cdata = configuration_data()

gst_dep = dependency('gstreamer-1.0', required: true, include_type: 'system')
nice_dep = dependency(
    'nice',
    version: '>=0.1.22',
    required: true,
    fallback: ['libnice', 'libnice_dep'],
    include_type: 'system',
)
soup_api = get_option('libsoup')
soup3 = false

if soup_api == '3'
    soup_dep = dependency('libsoup-3.0', required: true, include_type: 'system')
    soup3 = true
elif soup_api == '2'
    soup_dep = dependency('libsoup-2.4', required: true, include_type: 'system')
else
    soup_dep = dependency('libsoup-3.0', required: false, include_type: 'system')
    if soup_dep.found()
        soup3 = true
    else
        soup_dep = dependency('libsoup-2.4', required: true, include_type: 'system')
    endif
endif

bs_dep = [soup_dep, gst_dep, nice_dep]

pluginsdir = gst_dep.get_variable('pluginsdir')

cdata.set_quoted('VERSION', meson.project_version())
cdata.set_quoted('PACKAGE', meson.project_name())
cdata.set_quoted('LICENSE', meson.project_license())
cdata.set10('SOUP_3', soup3)

if soup3
    message('Using libsoup-3.0')
else
    message('Using libsoup-2.4')
endif

configure_file(
    input: 'config.h.in',
    output: 'config.h',
    configuration: cdata,
)
bs_incdir = include_directories('.')

subdir('gst/browser')
