// SPDX-License-Identifier: BSD-3-Clause
using System.Drawing.Imaging;
using static Program;

internal static class ClipboardSender
{
    // Snapshot the selected format on the caller's STA. Never re-read the
    // clipboard after device selection or while a transfer is in progress.
    internal static async Task<bool> Send()
    {
        try
        {
            var capture = Capture(Clipboard.GetDataObject() ?? throw new InvalidDataException());
            return await Task.Run(() => Deliver(capture())).ConfigureAwait(false);
        }
        catch (Exception ex)
        {
            string error = ex is System.Runtime.InteropServices.ExternalException
                ? T("无法读取剪贴板，请重新复制后重试。", "Cannot read the clipboard. Copy again and retry.")
                : T("请复制文件、文件夹、图片或纯文本。文本最多 256 KiB，PNG 图片最多 64 MiB。",
                    "Copy files, folders, an image or plain text. Text limit: 256 KiB. PNG limit: 64 MiB.");
            await Task.Run(() => ShowMessage(error, true)).ConfigureAwait(false);
            return false;
        }
    }

    // File managers can also advertise a preview or text path. Keep the
    // original file list in that case, including its order and extensions.
    internal static Func<DropPayload> Capture(IDataObject data)
    {
        if (data.GetDataPresent(DataFormats.FileDrop))
        {
            var paths = data.GetData(DataFormats.FileDrop) as string[] ?? throw new InvalidDataException();
            var files = DropPayload.FromFiles(paths);
            return () => files;
        }

        // PNG preserves alpha from browsers and editors. The standard Windows
        // bitmap format also handles screenshots that have no PNG representation.
        bool hasPng = false;
        foreach (var format in new[] { "PNG", "image/png" })
        {
            if (!data.GetDataPresent(format, false)) continue;
            hasPng = true;
            byte[]? bytes = data.GetData(format, false) switch
            {
                MemoryStream stream when stream.Length <= DropPayload.MaxPng => stream.ToArray(),
                byte[] raw when raw.Length <= DropPayload.MaxPng => (byte[])raw.Clone(),
                _ => null
            };
            if (bytes != null && DropPayload.HasPngHeader(bytes)) return () =>
            {
                using var source = new MemoryStream(bytes, writable: false);
                using var image = Image.FromStream(source);
                if (image.RawFormat.Guid != ImageFormat.Png.Guid) throw new InvalidDataException();
                return Encode(image);
            };
        }
        if (data.GetDataPresent(DataFormats.Bitmap))
        {
            var image = data.GetData(DataFormats.Bitmap) as Image ?? throw new InvalidDataException();
            var snapshot = (Image)image.Clone();
            return () => { using (snapshot) return Encode(snapshot); };
        }
        if (hasPng) throw new InvalidDataException();
        var text = data.GetData(DataFormats.UnicodeText) as string ?? data.GetData(DataFormats.Text) as string;
        var payload = DropPayload.FromText(text ?? "");
        return () => payload;
    }

    static DropPayload Encode(Image image)
    {
        using var output = new MemoryStream();
        image.Save(output, ImageFormat.Png);
        if (output.Length > DropPayload.MaxPng) throw new InvalidDataException();
        return DropPayload.FromPng(output.ToArray());
    }
}
