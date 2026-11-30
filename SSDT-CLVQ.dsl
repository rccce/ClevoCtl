/*
 * SSDT-CLVQ r1: passes the keyboard backlight keys (Fn with the numeric keypad /, *, -, +) to
 * ClevoCtl.kext r2 on macOS. Report section 8.16 (problem 14).
 *
 * MUST be used together with the OpenCore ACPI patch "_Q50 to XQ50" (DSDT, Find 5F51353000,
 * Replace 5851353000, Count 1). Without the patch this table fails to load (AE_ALREADY_EXISTS)
 * and nothing changes; SSDT-CLVK is a separate table and keeps working.
 *
 * Why: in this machine's DSDT (dsdt/DSDT.aml of 2026-11-30, md5 a4a4fd3ff2af17d489b128487d906fd3)
 * the EC query _Q50 reads the event code from EC field OEM4 and, for the backlight keys
 * (0x80 colour, 0x81 darker, 0x82 brighter, 0x9F on/off, as in ClevoService), only notifies
 * \_SB.WMI when \_SB.WMI.HKDR is 1. HKDR is set by WMI command 0x46, which Control Center sends on
 * Windows and nothing sends on macOS, so the keys are dropped (the user saw no reaction).
 *
 * What this table does, only under macOS (_OSI ("Darwin")):
 *  - _Q50 reads OEM4 once, counts the query (KQNT) and keeps the code (KQLV); \_SB.CLVK.KQ50
 *    returns (count << 8) | last code, so ClevoCtl can show whether the keys reach _Q50 at all.
 *  - For 0x80, 0x81, 0x82 and 0x9F it notifies \_SB.CLVK with that code and returns.
 *  - Every other code goes to the original method (XQ50), which reads OEM4 again: OEM4 is a byte of
 *    EC RAM, reading it does not change it (inferred; ClevoService does the same).
 * On other systems it calls XQ50 directly. Windows starts with F7 and never sees this table.
 *
 * SSDT-CLVQ.aml was compiled from this file with iasl (ACPICA, github.com/acpica/acpica,
 * 2026-11-30) and run in acpiexec together with this machine's DSDT (patched as in config.plist
 * plus _Q50 to XQ50), SSDT-BATT and SSDT-CLVK.
 */
DefinitionBlock ("", "SSDT", 2, "HACK", "CLVQ", 0x00000000)
{
    External (_SB_.CLVK, DeviceObj)
    External (_SB_.PCI0.LPCB.EC__, DeviceObj)
    External (_SB_.PCI0.LPCB.EC__.OEM4, FieldUnitObj)
    External (_SB_.PCI0.LPCB.EC__.XQ50, MethodObj)    // 0 Arguments

    Scope (\_SB.CLVK)
    {
        Name (KQNT, Zero)
        Name (KQLV, Zero)

        // (number of _Q50 queries since boot << 8) | last event code
        Method (KQ50, 0, NotSerialized)
        {
            Return (((KQNT << 0x08) | KQLV))
        }
    }

    Scope (\_SB.PCI0.LPCB.EC)
    {
        Method (_Q50, 0, NotSerialized)  // _Qxx: EC Query
        {
            If (_OSI ("Darwin"))
            {
                Local0 = OEM4 /* \_SB_.PCI0.LPCB.EC__.OEM4 */
                \_SB.CLVK.KQNT = ((\_SB.CLVK.KQNT + One) & 0x00FFFFFF)
                \_SB.CLVK.KQLV = Local0
                If ((((Local0 == 0x80) || (Local0 == 0x81)) || ((Local0 == 0x82) || (Local0 == 0x9F))))
                {
                    Notify (\_SB.CLVK, Local0)
                    Return (Zero)
                }
            }

            If (CondRefOf (\_SB.PCI0.LPCB.EC.XQ50))
            {
                \_SB.PCI0.LPCB.EC.XQ50 ()
            }

            Return (Zero)
        }
    }
}
