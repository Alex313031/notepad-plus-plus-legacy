
## Supported OS Table

This is the table for Notepad++ Legacy, a fork of Notepad++ that runs on Windows XP and later again. For upstream Notepad++ the last version that runs on Windows XP and Server 2003 is v7.9.2, and its own table is [here](https://github.com/notepad-plus-plus/notepad-plus-plus/blob/master/SUPPORTED_SYSTEM.md).

* The column **OS** is the list of different MS Windows generations.
* The column **last version can be run** is for the status of the latest release to be run under the OS. If the current (latest) version of this fork can be run under the specific OS, then the `current version`  will be indicated instead of version number. A version number is an upstream one.
* The column **supported** tells whether a bug that only shows under that OS is dealt with, and by whom. `This fork` is for the systems only this fork runs on: such a bug is reported [to this fork](https://github.com/Alex313031/notepad-plus-plus-legacy/issues) and not to the Notepad++ team. `Yes` and `No` are the Notepad++ team's own, as in the upstream table: Windows 7 and 8 run upstream Notepad++ as well, and the team does not treat bugs that only show there.

|           OS            | last version can be run  |      supported            |
|-------------------------|--------------------------|---------------------------|
| **Windows 95**          | v3.9                     |          No               |
| **Windows 98**          | v6.0                     |          No               |
| **Windows ME**          | v6.0                     |          No               |
| **Windows NT 4.0**      | v4.7.3                   |          No               |
| **Windows 2000**        | v6.6.9                   |          No               |
| **Windows XP**          | current version          |          This fork        |
| **Windows Server 2003** | current version          |          This fork        |
| **Windows Vista**       | current version          |          This fork        |
| **Windows Server 2008** | current version          |          This fork        |
| **Windows 7**           | current version          |          No               |
| **Windows 8**           | current version          |          No               |
| **Windows 8.1**         | current version          |          Yes              |
| **Windows 10**          | current version          |          Yes              |
| **Windows 11**          | current version          |          Yes              |

Both the 32-bit and the 64-bit build have been run on Windows XP through Windows 10.

The 32-bit build needs Windows XP. The 64-bit build needs Windows XP x64 Edition or Windows Server 2003 x64, the first 64-bit versions of Windows.

Some things are different before Windows Vista or Windows 10:

* Before Windows 10, dark mode does not follow the system, since those systems have no dark setting to follow. It can be turned on in the Preferences.
* Before Windows Vista, the Open and Save dialogs are the older ones of Windows, which lack the checkboxes Notepad++ adds to the newer dialogs.
* Before Windows Vista, a few symbols on buttons and in the menu bar are shown as similar plain characters, where the fonts of Windows do not have the symbol.
* Before Windows Vista, controls change state at once, without the fade of later systems.

*Note that the list is meant for the last SP of each version*
