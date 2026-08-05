# Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary

bs_sources = ['gstrrbrowsersink.c', 'sdp.c']

library(
    'gstrrbrowsersink',
    dependencies: bs_dep,
    gnu_symbol_visibility: 'hidden',
    install: true,
    install_dir: pluginsdir,
    sources: bs_sources,
    include_directories: bs_incdir,
)
