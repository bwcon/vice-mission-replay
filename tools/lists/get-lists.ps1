# Makes the lists for Mission & Moments Replay, from your own copy of the game (build 1.0.2.1).
#
# starts.txt: where each mission starts. rules.txt: the character, the partner and the hours that a mission needs.
# flow.txt: what the steps of the story change. details.txt and the folder tiles: the recap text and picture of each mission.
# shared-names.txt: the newest good names for mission parts, from all players. This file comes from GitHub, not from the game.
# It only reads the game. It reads the files with vicerpf (MIT, https://github.com/0x000NULL/vicerpf). If vicerpf.exe
# is not next to this script, it downloads version 0.3.3 from GitHub and compares the checksum. It asks you before any download.
#
#   -Game     the game folder, the one with the folder "pack" in it
#   -Out      where the lists go (default: the folder "game" of the mod). Delete that folder to undo all of it
#   -Vicerpf  your own vicerpf.exe
#   -NoRecap  without the recap texts and pictures
#   -NoNames  without the newest scene names
param([string]$Game, [string]$Out = (Join-Path (Split-Path $PSScriptRoot) 'game'), [string]$Vicerpf, [switch]$NoRecap, [switch]$NoNames)
$ErrorActionPreference = 'Stop'

$url = 'https://github.com/0x000NULL/vicerpf/releases/download/v0.3.3/vicerpf-v0.3.3-windows-x64.zip'
$sha = '9f45bf89c67b7e8d370206e7bca651cadc61b36d3e64b4a6303fb7360f083877'
$namesUrl = 'https://raw.githubusercontent.com/bwcon/vice-mission-replay/main/tools/stages/player_names.txt'
$startsIn = 'pack\story000\story000_script.rpf'
$startsEntry = 'levels/americas/script/scriptdatb_final.rpf/2df2f9204443fc32.zdatb'
$rulesIn = 'pack\story000\story000.rpf'
$rulesEntry = 'levels/americas/worldevents/worldeventsstory000.rpf/24d8a811d6e1dab7.zmt'
$flowEntry = 'levels/americas/script_data.rpf/flow_core.zmt'

# The mission ids of ViceHook's storylist.h (MIT, (c) 2026 Ethan Aldrich) and two more.
$missions = Get-Content (Join-Path $PSScriptRoot 'missions.txt') | Where-Object { $_ }

Add-Type -ReferencedAssemblies System.Xml -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Xml;
public static class MissionLists {
    public static uint Joaat(string text) {
        uint h = 0;
        foreach (char c in text.ToLowerInvariant()) { h += c; h += h << 10; h ^= h >> 6; }
        h += h << 3; h ^= h >> 11; return h + (h << 15);
    }
    // A record: mission id hash, kind, x, y, z, 4 more bytes. The first one with a place on the map counts.
    public static Dictionary<uint, float[]> Starts(byte[] data, uint[] wanted) {
        var want = new HashSet<uint>(wanted);
        var found = new Dictionary<uint, float[]>();
        for (int at = 0; at + 24 <= data.Length; at += 4) {
            uint id = BitConverter.ToUInt32(data, at);
            if (!want.Contains(id) || found.ContainsKey(id)) continue;
            uint kind = BitConverter.ToUInt32(data, at + 4);
            float x = BitConverter.ToSingle(data, at + 8), y = BitConverter.ToSingle(data, at + 12), z = BitConverter.ToSingle(data, at + 16);
            if (kind < 64 && Math.Abs(x) > 1 && Math.Abs(x) < 20000 && Math.Abs(y) > 1 && Math.Abs(y) < 20000 && z > -100 && z < 2000)
                found[id] = new[] { x, y, z };
        }
        return found;
    }
    // A number, a hash as 0x..., or a name that vicerpf knows.
    public static uint Hash(string text) {
        long n;
        if (text.StartsWith("0x")) return Convert.ToUInt32(text.Substring(2), 16);
        return long.TryParse(text, out n) ? unchecked((uint)n) : Joaat(text);
    }
    // The story graph: tables of "property: (step, value)". The lines for flow.txt, see flow_rules.h in the source.
    public static List<string> Flow(string file) {
        const uint FlagWhenDone = 0x6B2D33C9, FlagToSet = 0x6E4A88BF;
        var doc = new XmlDocument();
        doc.Load(file);
        var tables = new Dictionary<uint, SortedDictionary<uint, string>>();
        foreach (XmlElement table in doc.SelectNodes("/*/_0xEAB9E422/*/Item")) {
            XmlElement name = table["_0x6098A50E"], rows = table["_0x063FA3F2"];
            if (name == null || rows == null) continue;
            uint id = Hash(name.InnerText.Trim());
            if (!tables.ContainsKey(id)) tables[id] = new SortedDictionary<uint, string>();
            foreach (XmlNode row in rows.ChildNodes) {
                XmlElement step = row["_0x6098A50E"], value = row["_0x063FA3F2"];
                if (step != null && value != null) tables[id][Hash(step.InnerText.Trim())] = value.InnerText.Trim();
            }
        }
        Func<uint, SortedDictionary<uint, string>> get = id => tables.ContainsKey(id) ? tables[id] : new SortedDictionary<uint, string>();
        var lines = new List<string>();
        var timeout = get(Joaat("Timeout"));
        foreach (var r in get(FlagWhenDone)) lines.Add(string.Format("done {0:X8} {1:X8}", r.Key, Hash(r.Value)));
        foreach (var r in get(FlagToSet)) if (timeout.ContainsKey(r.Key)) lines.Add(string.Format("done {0:X8} {1:X8}", r.Key, Hash(r.Value)));
        foreach (var r in get(Joaat("ContentTag"))) lines.Add(string.Format("while {0:X8} {1:X8}", r.Key, Hash(r.Value)));
        var offer = get(0xFBD0AE3C);  // only the steps that offer something have this property
        foreach (var r in get(Joaat("ContentId"))) if (offer.ContainsKey(r.Key)) lines.Add(string.Format("offer {0:X8} {1}", r.Key, r.Value.ToLowerInvariant()));
        var state = get(Joaat("Config"));
        var now = get(Joaat("forceapply"));
        foreach (var r in get(Joaat("Selector")))
            if (state.ContainsKey(r.Key)) lines.Add(string.Format("map {0:X8} {1:X8} {2:X8} {3}", r.Key, Hash(r.Value), Hash(state[r.Key]), now.ContainsKey(r.Key) && now[r.Key] == "true" ? 1 : 0));
        return lines;
    }
}
'@

function Find-Game {
    if ($Game) { return $Game }
    # Runners keep the game folder in a file: "game-dir.txt" has only the path, "launcher-config.json" has it in quotes. First
    # the runner that has this mod (RUNNER\mods\MissionReplay\tools), then the others, the newest file first.
    $runner = Split-Path (Split-Path (Split-Path $PSScriptRoot))
    $files = @(if ($runner) { Join-Path $runner 'game-dir.txt' })
    $files += @(Get-ChildItem $env:APPDATA, $env:LOCALAPPDATA -Directory -Force -ErrorAction SilentlyContinue |
        ForEach-Object { (Join-Path $_.FullName 'launcher-config.json'), (Join-Path $_.FullName 'game-dir.txt') } |
        Where-Object { Test-Path -LiteralPath $_ } | Sort-Object { (Get-Item -LiteralPath $_).LastWriteTime } -Descending)
    foreach ($file in $files) {
        if (-not (Test-Path -LiteralPath $file)) { continue }
        $text = [IO.File]::ReadAllText($file)
        $paths = if ($file -like '*.txt') { ($text -split "`r?`n")[0].Trim() } else { [regex]::Matches($text, '"((?:[A-Za-z]:|\\\\\\\\)[^"]*)"') | ForEach-Object { $_.Groups[1].Value -replace '\\\\', '\' } }
        foreach ($folder in $paths) {
            while ($folder) {
                foreach ($f in $folder, (Join-Path $folder 'game')) { if (Test-Path -LiteralPath (Join-Path $f $startsIn)) { return $f } }
                $folder = Split-Path $folder
            }
        }
    }
    Add-Type -AssemblyName System.Windows.Forms
    $pick = New-Object System.Windows.Forms.FolderBrowserDialog
    $pick.Description = 'Choose the game folder: the one with the folder "pack" in it.'
    if ($pick.ShowDialog() -ne 'OK') { throw 'No game folder chosen. Nothing was changed.' }
    $pick.SelectedPath
}

# One question for all downloads. Sets $script:getNames.
function Find-Vicerpf {
    $mine = if ($Vicerpf) { $Vicerpf } else { Join-Path $PSScriptRoot 'vicerpf.exe' }
    $have = $Vicerpf -or (Test-Path -LiteralPath $mine)
    $script:getNames = $false
    if ($have -and $NoNames) { return $mine }
    if (-not $have) {
        Write-Host 'This needs vicerpf 0.3.3, a free tool that reads the game files (5 MB, from GitHub).'
        Write-Host "  $url"
    }
    if (-not $NoNames) {
        Write-Host 'It can also get the newest names for mission parts (a small text file, from GitHub).'
        Write-Host "  $namesUrl"
    }
    $yes = (Read-Host 'Download now? Type Y and press Enter') -match '^[Yy]'
    $script:getNames = $yes -and -not $NoNames
    if ($have) { return $mine }
    if (-not $yes) { throw 'Not downloaded. Nothing was changed.' }
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $zip = Join-Path $work 'vicerpf.zip'
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest $url -OutFile $zip -UseBasicParsing
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha) { throw 'The download does not have the right checksum. It was not used.' }
    Expand-Archive $zip (Join-Path $work 'vicerpf')
    (Get-ChildItem (Join-Path $work 'vicerpf') -Recurse -Filter vicerpf.exe | Select-Object -First 1).FullName
}

# The good names from all players. The mod checks each line again, the same way. "Update scene names" in the menu gets the same file.
function Save-Names {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $ProgressPreference = 'SilentlyContinue'
    $file = Join-Path $work 'names.txt'
    Invoke-WebRequest $namesUrl -OutFile $file -UseBasicParsing -TimeoutSec 15
    if ((Get-Item $file).Length -gt 1MB) { throw 'the file is too big' }
    $text = [IO.File]::ReadAllText($file)
    $lines = @($text -split "`r?`n" | Where-Object { $_ -cmatch '^[0-9A-F]{8} [0-9A-F]{8} \S+$' })
    if (-not $lines.Count -or -not $text.EndsWith("`n")) { throw 'this is not the list of names' }
    [IO.File]::WriteAllText((Join-Path $Out 'shared-names.txt'), ($lines -join "`n") + "`n")
    Write-Host "Scene names: $($lines.Count) names from players" -ForegroundColor Green
    # The names that you typed in the game (names.txt: SCRIPT STAGE SENT NAME). This script never changes them.
    $mine = Join-Path (Split-Path $PSScriptRoot) 'names.txt'
    if (-not (Test-Path -LiteralPath $mine)) { return }
    $new = @{}
    foreach ($l in $lines) { $f = $l -split ' ', 3; $new["$($f[0]) $($f[1])"] = $f[2] -replace '_', ' ' }
    $other = @(foreach ($l in [IO.File]::ReadAllLines($mine)) {
        $f = $l -split ' ', 4
        if ($f.Count -eq 4 -and $new.ContainsKey("$($f[0]) $($f[1])") -and $new["$($f[0]) $($f[1])"] -cne $f[3]) { $f[3] }
    })
    if ($other.Count) {
        Write-Host "The new list has another name for $($other.Count) of your own: $($other -join ', '). Yours stay." -ForegroundColor Yellow
        Write-Host 'To use the new ones, choose "Update scene names" in the F5 menu. It shows both names and asks you first.'
    }
}

function Get-Field($item, [string]$tag) {
    $e = $item.SelectSingleNode("_0x$tag")
    if ($e) { $e.InnerText.Trim() } else { '' }
}

# One line of rules.txt: id, first hour, last hour (-1: any), the id of the world event, what the player must know.
function Get-RuleLine([string]$mission, $event) {
    $from = -1; $to = -1; $words = @()
    foreach ($rule in $event.SelectNodes('_0xAD61EF62/Item')) {
        if ($rule.type -eq '_0x9E68A6C0') {
            $from = [int](Get-Field $rule 'C8B89731'); $to = [int](Get-Field $rule 'D99968E9')
            $words += "${from}:00 to ${to}:00"
        } elseif ($rule.type -eq '_0xC4BEF015') {  # the same as parts of a day
            $culture = [Globalization.CultureInfo]::InvariantCulture
            $from = [int][Math]::Round(24 * [double]::Parse((Get-Field $rule 'B72C5E85'), $culture)) % 24
            $to = [int][Math]::Round(24 * [double]::Parse((Get-Field $rule '1A68C028'), $culture))
            if ($to -eq 0) { $to = 24 }
            $words += "${from}:00 to ${to}:00"
        } elseif ($rule.type -eq '_0x09C6852F') {
            $people = [ordered]@{}
            foreach ($p in $rule.SelectNodes('.//Item[@type="_0x88D8E44E"]')) { $people[(Get-Field $p 'F249CB70')] = Get-Field $p '6C4F581A' }
            $names = @($people.Keys); $modes = @($people.Values | Select-Object -Unique)  # partner: 0 allowed, 1 not allowed, 2 needed
            $how = @{ '0' = ''; '1' = ', not grouped'; '2' = ', grouped' }
            $say = if ($modes.Count -eq 1 -and $modes[0] -eq '2') {
                if ($names.Count -eq 2) { 'Jason and Lucia grouped' } else { "play as $($names[0]), grouped with the other" }
            } elseif ($modes.Count -eq 1) { 'play as ' + ($names -join ' or ') + $how[$modes[0]] }
            else { 'play as ' + (($names | ForEach-Object { $_ + $how[$people[$_]] }) -join ' or ') }
            $words = @($say) + $words
        }
    }
    @($mission, $from, $to, (Get-Field $event 'E30A73B2'), ($words -join '; ')) -join "`t"
}

# The Story Recap of the game: one line with the text, and a picture of 512 x 256, for each mission. The menu shows them only
# for missions that the player finished.
function Save-Recap([string]$tool, [string]$game) {
    & $tool convert "$(Join-Path $game 'data.rpf')/data/lang/american_final.rpf/global.zldbmt" -o (Join-Path $work 'text') | Out-Null
    & $tool convert "$(Join-Path $game 'data.rpf')/data/ui/ui_content.rpf/bb07e51b07f62c2d.zmt" -o (Join-Path $work 'page') | Out-Null
    $texts = [IO.File]::ReadAllText((Get-ChildItem (Join-Path $work 'text') -Recurse -Filter *.json | Select-Object -First 1).FullName)
    $page = [IO.File]::ReadAllText((Get-ChildItem (Join-Path $work 'page') -Recurse -Filter *.xml | Select-Object -First 1).FullName)
    $tiles = Join-Path $Out 'tiles'
    New-Item -ItemType Directory -Force $tiles | Out-Null
    Add-Type -AssemblyName System.Drawing
    $lines = @(); $wanted = [ordered]@{}
    foreach ($block in ($page -split '<ID>' | Select-Object -Skip 1)) {
        $id = $block.Substring(0, $block.IndexOf('<'))
        $label = [regex]::Match($block, '<DescriptionLabel>(\w+_DESC_REPLAY)<').Groups[1].Value
        if (-not $label -or $wanted.Contains($id)) { continue }
        $text = [regex]::Match($texts, ('"0x{0:X8}":\s*"((?:[^"\\]|\\.)*)"' -f [MissionLists]::Joaat($label))).Groups[1].Value
        $text = ([regex]::Unescape($text) -replace '~[^~\s]*~', ' ' -replace '\s+', ' ').Trim()  # without the marks of the game
        if ($text) { $lines += "$id`t$text" }
        # The page names some pictures that the store does not have. The second kind of name is there.
        $wanted[$id] = @([regex]::Match($block, '<DisplayTiledTextureId>(\w+)<').Groups[1].Value) + (1..5 | ForEach-Object { "GRID_SML_L_CH${_}_$id" }) | Where-Object { $_ }
    }
    if ($lines.Count -lt 50) { throw "only $($lines.Count) texts found" }
    [IO.File]::WriteAllText((Join-Path $Out 'details.txt'), ($lines -join "`n") + "`n")
    $store = Join-Path $game 'data\ttdb\ui\ttdb_ui.ttpf'
    $done = 0; $pictures = 0
    foreach ($id in $wanted.Keys) {
        $done++
        Write-Progress -Activity 'Recap pictures' -Status "$done of $($wanted.Count)" -PercentComplete (100 * $done / $wanted.Count)
        $png = Join-Path $tiles "$id.png"
        if (Test-Path -LiteralPath $png) { $pictures++; continue }
        foreach ($name in $wanted[$id]) {
            $entry = (& $tool hash name64 $name).Trim().ToLowerInvariant() -replace '^0x', ''
            $one = Join-Path $work "tile-$id"
            & { $ErrorActionPreference = 'SilentlyContinue'; & $tool convert "$store/$entry" -o $one 2>$null | Out-Null }  # no picture with this name: an error text
            $found = Get-ChildItem $one -Recurse -Filter *.png -ErrorAction SilentlyContinue | Select-Object -First 1
            if (-not $found) { continue }
            $big = [Drawing.Image]::FromFile($found.FullName)
            $small = New-Object Drawing.Bitmap $big, 512, 256
            $small.Save($png, [Drawing.Imaging.ImageFormat]::Png)
            $small.Dispose(); $big.Dispose(); $pictures++
            break
        }
    }
    Write-Progress -Activity 'Recap pictures' -Completed
    Write-Host "Recap: $($lines.Count) texts and $pictures pictures" -ForegroundColor Green
}

$work = Join-Path ([IO.Path]::GetTempPath()) ("mission-replay-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $work | Out-Null
try {
    $game = Find-Game
    foreach ($f in $startsIn, $rulesIn) {
        if (-not (Test-Path -LiteralPath (Join-Path $game $f))) { throw "This is not the game folder, because it has no $f : $game" }
    }
    Write-Host "Game: $game"
    $tool = Find-Vicerpf

    & $tool convert "$(Join-Path $game $rulesIn)/$rulesEntry" -o (Join-Path $work 'rules') | Out-Null
    if ($LASTEXITCODE) { throw 'vicerpf could not read the start rules.' }
    & $tool convert "$(Join-Path $game $rulesIn)/$flowEntry" -o (Join-Path $work 'flow') | Out-Null
    if ($LASTEXITCODE) { throw 'vicerpf could not read the story steps.' }
    # .NET copies the bytes as they are: PowerShell 5 would change them, and a .cmd file breaks on a path with accents.
    $raw = Join-Path $work 'starts.bin'
    $start = New-Object Diagnostics.ProcessStartInfo $tool, "cat `"$(Join-Path $game $startsIn)/$startsEntry`""
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $cat = [Diagnostics.Process]::Start($start)
    $file = [IO.File]::Create($raw)
    try { $cat.StandardOutput.BaseStream.CopyTo($file) } finally { $file.Dispose() }
    $cat.WaitForExit()
    if ($cat.ExitCode) { throw 'vicerpf could not read the start places.' }

    $hash = @{}
    foreach ($m in $missions) { $hash[$m] = [MissionLists]::Hash($m) }
    $found = [MissionLists]::Starts([IO.File]::ReadAllBytes($raw), [uint32[]]@($hash.Values))
    $inv = [Globalization.CultureInfo]::InvariantCulture
    $xml = New-Object Xml.XmlDocument
    $xml.Load((Get-ChildItem (Join-Path $work 'rules') -Recurse -Filter *.xml | Select-Object -First 1).FullName)
    $events = @{}
    foreach ($e in $xml.SelectNodes('//Item[@type="_0x199C43CD"]')) { $events[[MissionLists]::Hash((Get-Field $e 'F8628AD3'))] = $e }  # a hash, or a name in newer versions of vicerpf
    $rules = foreach ($m in $missions) {
        $e = $events[$hash[$m]]
        if ($e) { Get-RuleLine $m $e }
    }
    $starts = foreach ($m in $missions) {
        $p = $null
        if ($found.ContainsKey($hash[$m])) { $p = $found[$hash[$m]] }
        elseif ($m -like '0x*' -and $events[$hash[$m]]) {  # a side mission: the place of its event
            $at = (Get-Field $events[$hash[$m]] '250C9748') -split ',' | ForEach-Object { [double]::Parse($_.Trim(), $inv) }
            if ($at.Count -ge 3 -and [Math]::Abs($at[0]) -gt 1 -and [Math]::Abs($at[1]) -gt 1) { $p = $at }
        }
        if ($p) { [string]::Format($inv, '{0} {1:F2} {2:F2} {3:F2}', $m, $p[0], $p[1], $p[2]) }
    }
    $flow = [MissionLists]::Flow((Get-ChildItem (Join-Path $work 'flow') -Recurse -Filter *.xml | Select-Object -First 1).FullName)
    if ($flow.Count -lt 500) { throw "Only $($flow.Count) story steps found. This mod needs game build 1.0.2.1." }
    if (@($starts).Count -lt 50 -or @($rules).Count -lt 50) { throw "Only $(@($starts).Count) starts and $(@($rules).Count) rules found. This mod needs game build 1.0.2.1." }

    New-Item -ItemType Directory -Force $Out | Out-Null
    [IO.File]::WriteAllText((Join-Path $Out 'starts.txt'), ($starts -join "`n") + "`n")
    [IO.File]::WriteAllText((Join-Path $Out 'rules.txt'), ($rules -join "`n") + "`n")
    [IO.File]::WriteAllText((Join-Path $Out 'flow.txt'), ($flow -join "`n") + "`n")
    Write-Host "Done: $(@($starts).Count) start places, $(@($rules).Count) start rules and $($flow.Count) story steps in $Out" -ForegroundColor Green
    if ($getNames) {
        try { Save-Names } catch { Write-Host "The scene names were not updated: $($_.Exception.Message). The mod works without them." -ForegroundColor Yellow }
    }
    if (-not $NoRecap) {
        Write-Host 'Now the recap texts and pictures. This can take a few minutes. You can close this window, the mod works without them.'
        try { Save-Recap $tool $game } catch { Write-Host "No recap: $($_.Exception.Message). The mod works without it." -ForegroundColor Yellow }
    }
} catch {
    Write-Host "It did not work: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}
