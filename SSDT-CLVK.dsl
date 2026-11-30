/*
 * SSDT-CLVK r1: a small ACPI device that ClevoCtl.kext attaches to, so that the kext can call
 * the Clevo WMI methods of this laptop (keyboard backlight now, fans later). Report section 8.16
 * (problem 14).
 *
 * Why a separate device: ClevoControl (datasone) reports a kernel panic when a kext evaluates
 * \_SB.WMI.WMBB directly on the WMI device; it and ClevoService (FreeJHack) both call it through
 * a method of their own device. This table does the same.
 *
 * What it calls (names from this machine: SSDT-BATT.aml references \_SB.WMI with GCMD, HKDR, EVNT,
 * IDTF, INDX and the EC command fields FCMD/FDAT/FBUF/FBF1/FBF2/RINF, the same names as the
 * P950HR DSDT in github.com/JesseVelden/Clevo-P950HR-Hackintosh, whose WMBB is read below; this
 * machine's own DSDT has not been read for this table):
 *  - WMBB (Arg0 instance, Arg1 command, Arg2 argument) sends "set" commands to SCMD; 0x67 is the
 *    RGB keyboard command (on/off, colour per zone, brightness, effects), 0x27 the white keyboard
 *    brightness.
 *  - "get" commands go to GCMD. On macOS GCMD is replaced by SSDT-BATT, whose Darwin branch calls
 *    CMDG without returning its value, so KGET calls \_SB.WMI.CMDG directly when it exists.
 *  0x52 returns the BIOS features (bit 0x40000000: white-only keyboard, bit 0x00400000: 3-zone RGB
 *  keyboard, chosen by EC RINF bit 4), 0x7A more features, 0x3D the white keyboard brightness.
 *
 * Only the commands listed in KSET and KGET pass; everything else returns Ones without touching
 * the firmware. The device exists only under macOS (_STA); Windows starts with F7 and never sees
 * this table. No rename patch is needed: nothing in the firmware is replaced.
 *
 * SSDT-CLVK.aml was compiled from this file with iasl (ACPICA, built from github.com/acpica/acpica
 * on 2026-11-30) and disassembled again to check it.
 */
DefinitionBlock ("", "SSDT", 2, "HACK", "CLVK", 0x00000000)
{
    External (_SB_.WMI_.WMBB, MethodObj)    // 3 Arguments
    External (_SB_.WMI_.CMDG, MethodObj)    // 3 Arguments (SSDT-BATT, macOS copy of GCMD)
    External (_SB_.WMI_.GCMD, MethodObj)    // 3 Arguments

    Scope (\_SB)
    {
        Device (CLVK)
        {
            Name (_HID, EisaId ("PNP0C02"))  // _HID: Hardware ID
            Name (_CID, "HACK0C1E")  // _CID: Compatible ID (ClevoCtl.kext matches this)
            Name (_UID, "ClevoCtl")  // _UID: Unique ID

            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }

                Return (Zero)
            }

            // Which firmware methods exist: bit 0 WMBB, bit 1 CMDG, bit 2 GCMD.
            Method (KCAP, 0, NotSerialized)
            {
                Local0 = Zero
                If (CondRefOf (\_SB.WMI.WMBB))
                {
                    Local0 |= One
                }

                If (CondRefOf (\_SB.WMI.CMDG))
                {
                    Local0 |= 0x02
                }

                If (CondRefOf (\_SB.WMI.GCMD))
                {
                    Local0 |= 0x04
                }

                Return (Local0)
            }

            // Set command Arg0 with argument Arg1. Returns the firmware's answer (the command
            // number on success), Ones if the command is not allowed or WMBB is missing.
            Method (KSET, 2, Serialized)
            {
                If (((Arg0 == 0x67) || (Arg0 == 0x27)))
                {
                    If (CondRefOf (\_SB.WMI.WMBB))
                    {
                        Return (\_SB.WMI.WMBB (Zero, Arg0, Arg1))
                    }
                }

                Return (Ones)
            }

            // Get command Arg0 with argument Arg1. Returns the value, Ones if not allowed.
            Method (KGET, 2, Serialized)
            {
                If ((((Arg0 == 0x52) || (Arg0 == 0x7A)) || (Arg0 == 0x3D)))
                {
                    If (CondRefOf (\_SB.WMI.CMDG))
                    {
                        Return (\_SB.WMI.CMDG (Zero, Arg0, Arg1))
                    }

                    If (CondRefOf (\_SB.WMI.WMBB))
                    {
                        Return (\_SB.WMI.WMBB (Zero, Arg0, Arg1))
                    }
                }

                Return (Ones)
            }
        }
    }
}
