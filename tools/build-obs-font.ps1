# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Oleg Kozhevnikov
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    foreach ($font in @(
        @{ Size = 14; Name = 'obs_font_14'; Range = '0x20-0x7e,0x400-0x45f,0xa0-0xff,0x2013-0x2014,0x2026' },
        @{ Size = 20; Name = 'obs_font_20'; Range = '0x20-0x7e,0x400-0x45f,0xa0-0xff,0x2013-0x2014,0x2026' },
        @{ Size = 32; Name = 'obs_digits_32'; Range = '0x20-0x5a' }
    )) {
        $fontArguments = @(
            '--yes', 'lv_font_conv@1.5.3',
            '--font', 'src/ui/fonts/RobotoMono-Regular.ttf', '--range', $font.Range,
            '--size', $font.Size, '--bpp', '4', '--format', 'lvgl', '--no-compress',
            '--lv-include', 'lvgl.h', '--output', ('src/ui/fonts/' + $font.Name + '.c')
        )
        & npx @fontArguments
        if ($LASTEXITCODE) { throw 'OBS font conversion failed' }
    }
} finally {
    Pop-Location
}
