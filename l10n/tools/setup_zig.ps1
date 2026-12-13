$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
[Net.ServicePointManager]::DefaultConnectionLimit = 64

$l10nDir      = Split-Path -Parent $PSScriptRoot
$toolchainDir = Join-Path $l10nDir ".toolchain"
$zigDir       = Join-Path $toolchainDir "zig"
$zigExe       = Join-Path $zigDir "zig.exe"

if (Test-Path $zigExe) {
    $ver = & $zigExe version
    Write-Output "Portable Zig already installed at ${zigExe} (version: ${ver})"
    exit 0
}

$zigVersion   = "0.13.0"
$archiveName  = "zig-windows-x86_64-$zigVersion.zip"
$expectedSize = 79163968
$expectedHash = "D859994725EF9402381E557C60BB57497215682E355204D754EE3DF75EE3C158"

# Official Zig community mirrors supporting HTTP Range + official fallback URLs
$rangeMirrors = [string[]]@(
    "https://zig.mirror.mschae23.de/zig/$archiveName",
    "https://zig.squirl.dev/$archiveName",
    "https://zig.savalione.com/$archiveName",
    "https://zig.chainsafe.dev/$archiveName"
)

$fallbackUrls = @(
    "https://pkg.alexrp.com/zig/$archiveName",
    "https://ziglang.org/download/$zigVersion/$archiveName"
)

if (-not (Test-Path $toolchainDir)) {
    New-Item -ItemType Directory -Path $toolchainDir -Force | Out-Null
}

$zipPath    = Join-Path $toolchainDir $archiveName
$extractTmp = Join-Path $toolchainDir "_zig_extract_tmp"

if ((Test-Path $zipPath) -and ((Get-Item $zipPath).Length -ne $expectedSize)) {
    Remove-Item $zipPath -Force -ErrorAction SilentlyContinue
}

if (-not ("ZigParallelDownloader" -as [type])) {
    Add-Type -ReferencedAssemblies "System.Net.Http" -TypeDefinition @"
using System;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Threading;
using System.Threading.Tasks;

public static class ZigParallelDownloader {
    public static void DownloadParallel(string[] urls, string outPath, long totalSize, int numChunks, int concurrency) {
        ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
        ServicePointManager.DefaultConnectionLimit = 64;

        byte[] fullBuffer = new byte[totalSize];
        long chunkSize = (totalSize + numChunks - 1) / numChunks;
        int completed = 0;

        using (SemaphoreSlim sem = new SemaphoreSlim(concurrency)) {
            Task[] tasks = new Task[numChunks];
            for (int i = 0; i < numChunks; i++) {
                int idx = i;
                long start = idx * chunkSize;
                long end = Math.Min(totalSize - 1, start + chunkSize - 1);
                tasks[idx] = Task.Run(async () => {
                    await sem.WaitAsync().ConfigureAwait(false);
                    try {
                        Exception lastErr = null;
                        for (int attempt = 0; attempt < urls.Length * 3; attempt++) {
                            string url = urls[(idx + attempt) % urls.Length];
                            try {
                                using (var handler = new HttpClientHandler())
                                using (var client = new HttpClient(handler)) {
                                    client.Timeout = TimeSpan.FromSeconds(45);
                                    var req = new HttpRequestMessage(HttpMethod.Get, url);
                                    req.Headers.Range = new RangeHeaderValue(start, end);
                                    using (var resp = await client.SendAsync(req, HttpCompletionOption.ResponseHeadersRead).ConfigureAwait(false)) {
                                        if (resp.StatusCode != HttpStatusCode.PartialContent) {
                                            throw new IOException("Expected 206 PartialContent, got " + resp.StatusCode);
                                        }
                                        int expectedLen = (int)(end - start + 1);
                                        using (var stream = await resp.Content.ReadAsStreamAsync().ConfigureAwait(false)) {
                                            int offset = 0;
                                            while (offset < expectedLen) {
                                                int r = await stream.ReadAsync(fullBuffer, (int)start + offset, expectedLen - offset).ConfigureAwait(false);
                                                if (r <= 0) throw new EndOfStreamException("Premature EOF on chunk " + idx);
                                                offset += r;
                                            }
                                        }
                                        int done = Interlocked.Increment(ref completed);
                                        if (done % 4 == 0 || done == numChunks) {
                                            Console.WriteLine(string.Format("  Progress: {0}/{1} chunks ({2:P0})", done, numChunks, (double)done / numChunks));
                                        }
                                        return;
                                    }
                                }
                            } catch (Exception ex) {
                                lastErr = ex;
                            }
                        }
                        throw new IOException("Chunk " + idx + " failed across all mirrors: " + (lastErr != null ? lastErr.Message : "unknown"));
                    } finally {
                        sem.Release();
                    }
                });
            }
            Task.WaitAll(tasks);
        }

        File.WriteAllBytes(outPath, fullBuffer);
    }
}
"@
}

if (-not (Test-Path $zipPath)) {
    $downloaded = $false
    try {
        Write-Output "Downloading $archiveName in parallel across $($rangeMirrors.Count) official Zig mirrors ..."
        [ZigParallelDownloader]::DownloadParallel($rangeMirrors, $zipPath, $expectedSize, 32, 16)
        $hashCheck = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToUpperInvariant()
        if ($hashCheck -eq $expectedHash) {
            $downloaded = $true
        } else {
            Write-Warning "SHA256 mismatch after parallel download: got $hashCheck"
            Remove-Item $zipPath -Force -ErrorAction SilentlyContinue
        }
    } catch {
        Write-Warning "Parallel range download failed ($($_.Exception.Message)), falling back to Invoke-WebRequest..."
        Remove-Item $zipPath -Force -ErrorAction SilentlyContinue
    }

    if (-not $downloaded) {
        foreach ($url in $fallbackUrls) {
            try {
                Write-Output "Downloading $url via Invoke-WebRequest ..."
                Invoke-WebRequest -Uri $url -OutFile $zipPath -UseBasicParsing
                if ((Test-Path $zipPath) -and ((Get-Item $zipPath).Length -eq $expectedSize)) {
                    $hashCheck = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToUpperInvariant()
                    if ($hashCheck -eq $expectedHash) {
                        $downloaded = $true
                        break
                    }
                }
            } catch {
                Write-Warning "Download failed from ${url}: $($_.Exception.Message)"
            }
            Remove-Item $zipPath -Force -ErrorAction SilentlyContinue
        }
    }

    if (-not $downloaded) {
        throw "Failed to download and verify $archiveName"
    }
}

$actualHash = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToUpperInvariant()
if ($actualHash -ne $expectedHash) {
    Remove-Item $zipPath -Force -ErrorAction SilentlyContinue
    throw "SHA256 mismatch for ${archiveName}: expected $expectedHash, got $actualHash"
}

if (Test-Path $extractTmp) {
    Remove-Item $extractTmp -Recurse -Force
}
if (Test-Path $zigDir) {
    Remove-Item $zigDir -Recurse -Force
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
Write-Output "Extracting $archiveName ..."
[System.IO.Compression.ZipFile]::ExtractToDirectory($zipPath, $extractTmp)

$innerDir = Join-Path $extractTmp "zig-windows-x86_64-$zigVersion"
if (-not (Test-Path (Join-Path $innerDir "zig.exe"))) {
    $found = Get-ChildItem -Path $extractTmp -Directory | Select-Object -First 1
    if ($null -eq $found) {
        throw "Could not find inner Zig directory inside extracted archive"
    }
    $innerDir = $found.FullName
}

Move-Item -Path $innerDir -Destination $zigDir
Remove-Item $extractTmp -Recurse -Force
Remove-Item $zipPath -Force -ErrorAction SilentlyContinue

if (-not (Test-Path $zigExe)) {
    throw "zig.exe missing after extraction at $zigExe"
}

$installedVer = & $zigExe version
Write-Output "Installed portable Zig $installedVer at $zigExe"
