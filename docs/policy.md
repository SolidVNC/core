# Policies

An administrator can make settings for many computers. A user cannot change
them. The library `solidvnc::policy` reads these settings and makes the files for
the Group Policy editor of Windows.

## Places

| System | Place | Written by |
| --- | --- | --- |
| Windows | `HKEY_LOCAL_MACHINE\Software\Policies\SolidVNC\Server` and `...\Client` | Group Policy, or a registry file |
| Windows, for one user | `HKEY_CURRENT_USER\Software\Policies\SolidVNC\Client` | Group Policy |
| macOS | `/Library/Managed Preferences/com.solidvnc.server.plist` and `com.solidvnc.client.plist` | A profile from a device management service |
| macOS, for one user | `/Library/Managed Preferences/USER/com.solidvnc.client.plist` | The same |
| Linux, other Unix systems, and Mac OS X 10.4 | `/etc/solidvnc/policy/server.conf` and `client.conf` | The administrator, or a configuration tool |

DOS, the classic Mac OS, Android, iPhone and iPad have no policies.

The server reads only the policies of the computer. If the computer and the
user have a policy with the same name, the client uses that of the computer.

## Values

Each policy has the name and the value of a setting of the program.

- On Linux, each line is `name = value`. A line that starts with `#` is a
  comment.
- In the registry, a value has the type `REG_SZ`, or `REG_DWORD` for a number.
- In a profile, a value is a string, an integer or a boolean. `true` is `on`,
  and `false` is `off`.

A name has only letters, digits and `-`. Large and small letters are the same.

All users of the computer can read the policies. Do not put a password or a key
in a policy.

## Errors

`systemPolicy()` gives an error if a policy is not correct, or if the program
cannot read it. This includes a closed directory, because it can hide a policy.
Then the program must not continue. If it did, a small error
could remove an access rule.

The library does not know the settings of a program. Thus the program must do
these steps:

1. Call `systemPolicy()`.
2. Set each value that `Policy::values()` has, after the settings of the user.
3. Stop with an error if there is a name that the program does not know.
4. Show each setting that `Policy::find()` finds as locked.

## Files for the Group Policy editor

`makeTemplate()` makes an ADMX file and its English ADML file from the table of
the settings. To use them, copy the ADMX file to `C:\Windows\PolicyDefinitions`
and the ADML file to `C:\Windows\PolicyDefinitions\en-US`. In a domain, use the
central store. The settings are then in "Administrative Templates", "SolidVNC
Server" or "SolidVNC Client".
