if 'false' == get_option('dev')
    subdir_done()
endif

message('Development mode enabled!')

# Copyright (C) 2025-2026 RidgeRun, LLC (http://www.ridgerun.com)
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-RidgeRun-Proprietary

pre_commit = find_program('pre-commit', required: false)
if not pre_commit.found()
    error(
        'Dev mode is enabled but pre-commit is not installed. Please install it to proceed.',
    )
endif

run_command(
    pre_commit,
    [
        'install',
        '-t', 'pre-commit',
        '-t', 'pre-push',
        '-t', 'pre-merge-commit',
        '-t', 'commit-msg',
    ],
    check: true,
)

options = [
    ['werror', true, ['-Werror'], []],
    ['buildtype', 'debug', ['-ggdb3', '-O0'], []],
]

foreach option : options
    name = option[0]
    unset_value = get_option(name)
    desired_value = option[1]
    cc_value = option[2]
    ld_value = option[3]

    if unset_value == get_option(name)
        if 'true' == get_option('dev')
            message('Strict dev mode, setting @0@'.format(cc_value))
            if cc_value.length() > 0
                add_project_arguments(cc_value, language: 'c')
            endif
            if ld_value.length() > 0
                add_project_link_arguments(ld_value, language: 'c')
            endif
        else
            warning(
                '-D@0@=@1@\tReconfigure with -D@0@=@2@'.format(name, unset_value, desired_value),
            )
        endif
    endif
endforeach
