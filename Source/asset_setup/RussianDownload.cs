using System.Net.Http;
using System.Security.Cryptography;

namespace Catherine.AssetSetup;

static class RussianDownload
{
    // Pin the first standalone release so this asset is available even before a new build is published.
    const string Url = "https://github.com/ThreeToucansInATrenchcoat/catherinefullbody/releases/download/v2.0.2/Russian.pak";
    const long Size = 132983780;
    const string Digest = "E9017047AC303C93A17371EA4E08C857CC54E606A08E90121E303BEFD45BFDA8";

    public static void Install(Action<ProgressState> report, CancellationToken cancel)
    {
        // The launcher may redirect game data. The language loader always looks beside the game.
        string root = OperatingSystem.IsWindows() ? Path.GetDirectoryName(Environment.ProcessPath!)!
            : Environment.GetEnvironmentVariable("CATHERINE_GAME_DIRECTORY") ?? AppContext.BaseDirectory;
        string target = Path.Combine(root, "Russian.pak");
        if (File.Exists(target)) return;
        string temp = target + "." + Guid.NewGuid().ToString("N") + ".part";
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancel);
            timeout.CancelAfter(TimeSpan.FromMinutes(15));
            var token = timeout.Token;
            const string stage = "Downloading Russian translation";
            report(new(stage, "Connecting to GitHub", 0));
            using var client = new HttpClient();
            client.DefaultRequestHeaders.UserAgent.ParseAdd("Catherine-PC-Setup/1.0");
            using var response = client.GetAsync(Url, HttpCompletionOption.ResponseHeadersRead, token).GetAwaiter().GetResult();
            response.EnsureSuccessStatusCode();
            if (response.Content.Headers.ContentLength is long size && size != Size)
                throw new IOException("Unexpected Russian.pak size.");
            using var input = response.Content.ReadAsStream(token);
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                byte[] buffer = new byte[128 * 1024];
                long total = 0;
                int count;
                while ((count = input.ReadAsync(buffer.AsMemory(), token).GetAwaiter().GetResult()) > 0)
                {
                    total += count;
                    if (total > Size) throw new IOException("Russian.pak is larger than expected.");
                    output.Write(buffer, 0, count);
                    hash.AppendData(buffer, 0, count);
                    report(new(stage, $"{(total + 999999) / 1000000} / 133 MB", (double)total / Size));
                }
                if (total != Size || Convert.ToHexString(hash.GetHashAndReset()) != Digest)
                    throw new IOException("Russian.pak failed verification.");
            }
            cancel.ThrowIfCancellationRequested();
            File.Move(temp, target);
        }
        catch (Exception e) when (!cancel.IsCancellationRequested && e is IOException or HttpRequestException or UnauthorizedAccessException or OperationCanceledException)
        {
            throw new IOException("Could not install Russian.pak. Retry or uncheck the translation and install it manually later. " + e.Message);
        }
        finally { File.Delete(temp); }
    }
}
