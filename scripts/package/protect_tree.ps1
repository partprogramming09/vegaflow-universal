<#
.SYNOPSIS
    Protect-VegaTree: makes a folder tree owned by Administrators with a fixed DACL, acting only on open handles.
.DESCRIPTION
    Dot-sourced by install.ps1 and scripts\setup_tasks.ps1. `icacls /T` walks by path and follows a junction that
    another account creates after a link check, so this walks with handles instead: every item is opened with
    FILE_FLAG_OPEN_REPARSE_POINT and share READ|WRITE only (nobody can rename or replace it while it is held), must not
    be a reparse point, must have the final path that was expected (a redirected parent shows up here), and gets its
    owner and DACL through that handle. A directory stays open while its children are processed. The first link or
    path mismatch throws and nothing else is touched.
    Root: owner Administrators, protected DACL SYSTEM F, Administrators F, Users RX (inheritable). Everything below:
    owner Administrators and that DACL inherited (what `icacls /reset` leaves). SIDs only, never account names.
#>
$script:VegaTreeSource = @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32.SafeHandles;

public static class VegaTreeProtector
{
    const uint READ_CONTROL = 0x20000, WRITE_DAC = 0x40000, WRITE_OWNER = 0x80000, FILE_READ_ATTRIBUTES = 0x80;
    const uint FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2, OPEN_EXISTING = 3;
    const uint FILE_FLAG_BACKUP_SEMANTICS = 0x02000000, FILE_FLAG_OPEN_REPARSE_POINT = 0x00200000;
    const uint ATTR_DIRECTORY = 0x10, ATTR_REPARSE_POINT = 0x400;
    const uint OWNER_INFO = 1, DACL_INFO = 4, PROTECTED_DACL_INFO = 0x80000000, UNPROTECTED_DACL_INFO = 0x20000000;
    const int FullControl = 0x1F01FF, ReadExecute = 0x1200A9;

    [StructLayout(LayoutKind.Sequential)]
    struct FILETIME { public uint Low; public uint High; }

    [StructLayout(LayoutKind.Sequential)]
    struct BY_HANDLE_FILE_INFORMATION
    {
        public uint FileAttributes; public FILETIME CreationTime; public FILETIME LastAccessTime; public FILETIME LastWriteTime;
        public uint VolumeSerialNumber; public uint FileSizeHigh; public uint FileSizeLow; public uint NumberOfLinks;
        public uint FileIndexHigh; public uint FileIndexLow;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct LUID { public uint Low; public int High; }

    [StructLayout(LayoutKind.Sequential)]
    struct TOKEN_PRIVILEGES { public uint Count; public LUID Luid; public uint Attributes; }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle h, out BY_HANDLE_FILE_INFORMATION info);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern uint GetFinalPathNameByHandleW(SafeFileHandle h, StringBuilder path, uint length, uint flags);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern uint GetLongPathNameW(string shortPath, StringBuilder longPath, uint length);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool SetKernelObjectSecurity(SafeFileHandle h, uint info, byte[] descriptor);
    [DllImport("kernel32.dll")]
    static extern IntPtr GetCurrentProcess();
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool LookupPrivilegeValueW(string system, string name, out LUID luid);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool AdjustTokenPrivileges(IntPtr token, bool disableAll, ref TOKEN_PRIVILEGES state, uint length, IntPtr previous, IntPtr returned);
    [DllImport("kernel32.dll")]
    static extern bool CloseHandle(IntPtr h);

    static string Win32Text(int code) { return new System.ComponentModel.Win32Exception(code).Message; }

    // An elevated token carries these privileges disabled; a folder another account owns cannot be opened for WRITE_OWNER without them.
    static void EnablePrivileges()
    {
        IntPtr token;
        if (!OpenProcessToken(GetCurrentProcess(), 0x28, out token))
            throw new InvalidOperationException("No se pudo abrir el token del proceso: " + Win32Text(Marshal.GetLastWin32Error()));
        try
        {
            foreach (string name in new string[] { "SeTakeOwnershipPrivilege", "SeRestorePrivilege", "SeBackupPrivilege" })
            {
                TOKEN_PRIVILEGES tp = new TOKEN_PRIVILEGES();
                tp.Count = 1; tp.Attributes = 2;
                if (!LookupPrivilegeValueW(null, name, out tp.Luid))
                    throw new InvalidOperationException("No se encontró el privilegio " + name + ".");
                AdjustTokenPrivileges(token, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero);
                int err = Marshal.GetLastWin32Error();
                if (err != 0)
                    throw new InvalidOperationException("Falta el privilegio " + name + ": ¿se ejecuta como administrador?");
            }
        }
        finally { CloseHandle(token); }
    }

    static string StripPrefix(string p)
    {
        if (p.StartsWith("\\\\?\\UNC\\", StringComparison.Ordinal)) return "\\" + p.Substring(7);
        if (p.StartsWith("\\\\?\\", StringComparison.Ordinal)) return p.Substring(4);
        return p;
    }

    static string FinalPath(SafeFileHandle h, string shown)
    {
        StringBuilder sb = new StringBuilder(1024);
        uint n = GetFinalPathNameByHandleW(h, sb, (uint)sb.Capacity, 0);
        if (n > sb.Capacity) { sb = new StringBuilder((int)n + 1); n = GetFinalPathNameByHandleW(h, sb, (uint)sb.Capacity, 0); }
        if (n == 0) throw new InvalidOperationException("No se pudo leer la ruta final de " + shown + ": " + Win32Text(Marshal.GetLastWin32Error()));
        return StripPrefix(sb.ToString());
    }

    static byte[] BuildDescriptor(bool root, bool directory)
    {
        SecurityIdentifier system = new SecurityIdentifier("S-1-5-18");
        SecurityIdentifier admins = new SecurityIdentifier("S-1-5-32-544");
        SecurityIdentifier users = new SecurityIdentifier("S-1-5-32-545");
        AceFlags flags = root ? (AceFlags.ObjectInherit | AceFlags.ContainerInherit)
            : directory ? (AceFlags.ObjectInherit | AceFlags.ContainerInherit | AceFlags.Inherited) : AceFlags.Inherited;
        RawAcl acl = new RawAcl(GenericAcl.AclRevision, 3);
        acl.InsertAce(0, new CommonAce(flags, AceQualifier.AccessAllowed, FullControl, system, false, null));
        acl.InsertAce(1, new CommonAce(flags, AceQualifier.AccessAllowed, FullControl, admins, false, null));
        acl.InsertAce(2, new CommonAce(flags, AceQualifier.AccessAllowed, ReadExecute, users, false, null));
        ControlFlags control = ControlFlags.DiscretionaryAclPresent | ControlFlags.DiscretionaryAclAutoInherited;
        if (root) control |= ControlFlags.DiscretionaryAclProtected;
        RawSecurityDescriptor sd = new RawSecurityDescriptor(control, admins, null, null, acl);
        byte[] bytes = new byte[sd.BinaryLength];
        sd.GetBinaryForm(bytes, 0);
        return bytes;
    }

    static void Apply(SafeFileHandle h, string shown, bool root, bool directory)
    {
        uint info = OWNER_INFO | DACL_INFO | (root ? PROTECTED_DACL_INFO : UNPROTECTED_DACL_INFO);
        if (!SetKernelObjectSecurity(h, info, BuildDescriptor(root, directory)))
            throw new InvalidOperationException("No se pudieron fijar propietario y permisos de " + shown + ": " + Win32Text(Marshal.GetLastWin32Error()));
    }

    static void Walk(string path, bool root)
    {
        using (SafeFileHandle h = CreateFileW("\\\\?\\" + path, READ_CONTROL | WRITE_DAC | WRITE_OWNER | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, IntPtr.Zero))
        {
            if (h.IsInvalid)
                throw new InvalidOperationException("No se pudo abrir " + path + ": " + Win32Text(Marshal.GetLastWin32Error()));
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(h, out fi))
                throw new InvalidOperationException("No se pudo leer " + path + ": " + Win32Text(Marshal.GetLastWin32Error()));
            if ((fi.FileAttributes & ATTR_REPARSE_POINT) != 0)
                throw new InvalidOperationException(path + " es un enlace. No se sigue: no se tocó nada más.");
            string final = FinalPath(h, path);
            if (!string.Equals(final, path, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException(path + " resuelve a " + final + ": una carpeta superior es un enlace o cambió. No se tocó nada más.");
            bool directory = (fi.FileAttributes & ATTR_DIRECTORY) != 0;
            if (root && !directory) throw new InvalidOperationException(path + " no es una carpeta.");
            if (!directory && fi.NumberOfLinks > 1)
                throw new InvalidOperationException(path + " tiene otro enlace físico (otro nombre apunta al mismo archivo). No se tocó.");
            Apply(h, path, root, directory);
            if (directory)
                foreach (string child in Directory.GetFileSystemEntries(path)) Walk(child, false);
        }
    }

    public static void Protect(string root)
    {
        EnablePrivileges();
        string full = Path.GetFullPath(root).TrimEnd('\\');
        StringBuilder sb = new StringBuilder(1024);
        uint n = GetLongPathNameW(full, sb, (uint)sb.Capacity);
        if (n > 0 && n < sb.Capacity) full = sb.ToString();
        Walk(full, true);
    }
}
'@
if (-not ('VegaTreeProtector' -as [type])) { Add-Type -TypeDefinition $script:VegaTreeSource -Language CSharp }

function Protect-VegaTree {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$Path)
    try { [VegaTreeProtector]::Protect($Path) }
    catch {
        $ex = $_.Exception
        while ($ex.InnerException) { $ex = $ex.InnerException }
        throw "Protect-VegaTree: $($ex.Message)"
    }
}
