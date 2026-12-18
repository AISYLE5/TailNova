// SPDX-License-Identifier: BSD-3-Clause
using System.IO.Compression;
using System.Text;
using static Program;

// Inspect the directory tree before starting the CLI. Store names only,
// then stream each file into the ZIP on the child's stdin.
internal sealed class FolderArchive
{
    readonly List<(string Path, string Entry, bool Directory)> entries = new();
    internal string Name { get; }

    internal sealed class Unsupported(string message) : IOException(message);

    internal static void CheckAttributes(FileAttributes attributes)
    {
        if ((attributes & FileAttributes.ReparsePoint) != 0)
            throw new Unsupported(T("文件夹中含有链接或重解析点，未打包该文件夹。",
                "Cannot archive a folder containing links or reparse points."));
    }

    internal FolderArchive(string path)
    {
        var root = new DirectoryInfo(path);
        if (root.Parent == null)
            throw new Unsupported(T("请选取具体文件夹，不能发送整个驱动器或共享根目录。",
                "Select a folder instead of a drive or share root."));
        Name = root.Name + ".zip";
        var pending = new Stack<(DirectoryInfo Directory, string Prefix)>();
        pending.Push((root, root.Name + "/"));
        while (pending.Count != 0)
        {
            var (directory, prefix) = pending.Pop();
            CheckAttributes(File.GetAttributes(directory.FullName));
            entries.Add((directory.FullName, prefix, true));
            foreach (var child in directory.EnumerateFileSystemInfos())
            {
                CheckAttributes(child.Attributes);
                if (child is DirectoryInfo nested)
                    pending.Push((nested, prefix + child.Name + "/"));
                else
                    entries.Add((child.FullName, prefix + child.Name, false));
            }
        }
    }

    internal void WriteTo(Stream output)
    {
        using var pipe = new ZipOutput(output);
        using var zip = new ZipArchive(pipe, ZipArchiveMode.Create, leaveOpen: true, Encoding.UTF8);
        foreach (var (path, name, directory) in entries)
        {
            var attributes = File.GetAttributes(path);
            CheckAttributes(attributes);
            if (((attributes & FileAttributes.Directory) != 0) != directory) throw new IOException();
            var entry = zip.CreateEntry(name, CompressionLevel.Fastest);
            var time = File.GetLastWriteTime(path);
            if (time.Year is >= 1980 and <= 2107) entry.LastWriteTime = time;
            if (directory) continue;
            using var file = File.OpenRead(path);
            using var target = entry.Open();
            file.CopyTo(target);
        }
    }

    // .NET Framework's ZIP writer reads Position even on non-seekable streams
    // to calculate directory offsets. A process pipe has no native Position.
    sealed class ZipOutput(Stream sink) : Stream
    {
        long written;
        public override bool CanRead => false;
        public override bool CanSeek => false;
        public override bool CanWrite => true;
        public override long Length => written;
        public override long Position { get => written; set => throw new NotSupportedException(); }
        public override void Flush() => sink.Flush();
        public override void Write(byte[] buffer, int offset, int count)
        {
            sink.Write(buffer, offset, count);
            written += count;
        }
        public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
    }
}
