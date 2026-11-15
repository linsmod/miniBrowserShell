param([int]$Port = 8768, [int]$Seconds = 40)

$listener = [System.Net.HttpListener]::new()
$listener.Prefixes.Add("http://127.0.0.1:$Port/")
$listener.Start()
$deadline = (Get-Date).AddSeconds($Seconds)

while ((Get-Date) -lt $deadline) {
    $task = $listener.GetContextAsync()
    while (-not $task.AsyncWaitHandle.WaitOne(250)) {
        if ((Get-Date) -ge $deadline) { break }
    }
    if (-not $task.IsCompleted) { continue }
    $ctx = $task.Result
    $path = $ctx.Request.Url.AbsolutePath
    if ($path -eq '/page') {
        $html = '<html><body style="font:16px sans-serif"><h1>download test</h1><a id="d" href="/file.bin" download="file.bin">download link</a></body></html>'
        $bytes = [Text.Encoding]::UTF8.GetBytes($html)
        $ctx.Response.ContentType = 'text/html'
        $ctx.Response.ContentLength64 = $bytes.Length
        $ctx.Response.OutputStream.Write($bytes, 0, $bytes.Length)
    } elseif ($path -eq '/slow.bin') {
        # Headers arrive at once, the body drips: the shell starts a real job
        # (state 0) that is still running when a test kills the process.
        $total = 1048576
        $chunk = New-Object byte[] 16384
        for ($i = 0; $i -lt $chunk.Length; $i++) { $chunk[$i] = 66 }
        $ctx.Response.ContentType = 'application/octet-stream'
        $ctx.Response.AddHeader('Content-Disposition', 'attachment; filename="slow.bin"')
        $ctx.Response.ContentLength64 = $total
        try {
            for ($sent = 0; $sent -lt $total; $sent += $chunk.Length) {
                $ctx.Response.OutputStream.Write($chunk, 0, $chunk.Length)
                $ctx.Response.OutputStream.Flush()
                Start-Sleep -Milliseconds 120
            }
        } catch {
            # The client went away mid-body: expected when a test kills it.
        }
        $ctx.Response.Close()
        continue
    } else {
        $bytes = New-Object byte[] 1048576
        for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = 65 }
        $ctx.Response.ContentType = 'application/octet-stream'
        $ctx.Response.AddHeader('Content-Disposition', 'attachment; filename="file.bin"')
        $ctx.Response.ContentLength64 = $bytes.Length
        $ctx.Response.OutputStream.Write($bytes, 0, $bytes.Length)
    }
    $ctx.Response.Close()
}
$listener.Stop()
