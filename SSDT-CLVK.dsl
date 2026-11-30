/*
 * SSDT-CLVK r3: a small ACPI device that ClevoCtl.kext attaches to, so that the kext can call
 * the Clevo WMI methods of this laptop (keyboard backlight; fan readings since r2). Report
 * section 8.16 (problem 14).
 *
 * New in r3 (ClevoCtl r7), CPU fan control on battery:
 *  - KSET also passes the fan "set" commands 0x68 and 0x69 to WMBB (SCMD, the firmware's own code):
 *      0x68: one duty byte per fan, bits 0-7 fan 1 (CPU) .. bits 24-31 fan 4; SCMD writes each to the
 *            EC with FDAT = fan number, FBUF = duty, FCMD = 0xC1, and returns 0x68.
 *            Refused here (0xFFFFFFFE) when the fan 1 byte is below 0x40 (25 %), so a wrong
 *            argument cannot stop the CPU fan. The EC's own lowest duty seen on this machine is 0x47.
 *      0x69: back to automatic, bit 0 fan 1 .. bit 3 fan 4 (FDAT = 0xFF, FBUF = fan, FCMD = 0xC1);
 *            returns 0x69.
 *    0x79 (fan mode and other options) still does not pass.
 *  - KPWR returns the EC's AC bit (ADP, bit 0 of EC RAM 0x10, the value _PSR reports), read from
 *    memory without calling _PSR (which would run ADJP).
 *
 * New in r2 (ClevoCtl r6), read-only fan readings:
 *  - KGET also passes the fan "get" commands 0x63, 0x64, 0x6E, 0x6F, 0x70, 0x71 to CMDG.
 *    tuxedo-drivers calls 0x63, 0x64, 0x6E FANINFO1..3; tuxedo-control-center reads the duty
 *    (0..255) in bits 0-7 and a temperature in bits 16-23 of the answer. In this DSDT each of them
 *    writes FDAT (a sub-index 0..5) and FCMD = 0xC0 to the EC, reads FDAT/FBUF/FBF1/FBF2 back and
 *    writes FCMD = 0 (the firmware's own code; SSDT-BATT's CMDG has the same code). No fan
 *    "set" command (0x68, 0x69, 0x79) passes KSET.
 *  - KFAN reads bytes of the EC RAM that the DSDT maps at SystemMemory 0xFF700100 (its region
 *    \_SB.PCI0.LPCB.EC.RAM; SSDT-BATT reads the same address as XRAM, so this path works on
 *    macOS). Only memory reads, nothing is written:
 *      0x07 TMP (the thermal zone's _TMP, deg C), 0xC7 VGAT, 0x92..0x97 CVRT GTVR FANT SKNT AMBT
 *      MCRT, 0xCE DUT1, 0xCF DUT2, 0xD0..0xD5 RPM1 RPM2 RPM4 (16 bits each), 0xE0..0xE1 RPM3.
 *    The DSDT names these fields but no firmware method uses them except TMP. ClevoService reads
 *    0xD0/0xD1, 0xD2/0xD3 and 0xE0/0xE1 as fan speed, high byte first, RPM = 2156220 / value.
 *    Returned as a package of 20 integers: ECOK (or Ones if it does not exist), the 18 bytes in
 *    the order above, and 2 (the layout version of the package).
 *
 * Why a separate device: ClevoControl (datasone) reports a kernel panic when a kext evaluates
 * \_SB.WMI.WMBB directly on the WMI device; it and ClevoService (FreeJHack) both call it through
 * a method of their own device. This table does the same.
 *
 * What it calls (read in this machine's DSDT, dsdt/DSDT.aml of 2026-11-30, md5
 * a4a4fd3ff2af17d489b128487d906fd3, ALASKA "A M I " 0x01072009, the same code as the P950HR DSDT
 * in github.com/JesseVelden/Clevo-P950HR-Hackintosh):
 *  - \_SB.WMI.WMBB (Arg0 instance, Arg1 command, Arg2 argument) sends "set" commands to SCMD;
 *    0x67 is the RGB keyboard command (on/off, colour per zone, brightness, effects) and returns
 *    0x67; 0x27 is the white keyboard brightness and returns Ones (its block in SCMD has no
 *    Return, SCMD ends with Return (Ones)).
 *  - "get" commands go to GCMD. On macOS GCMD is replaced by SSDT-BATT, whose Darwin branch calls
 *    CMDG without returning its value, so KGET calls \_SB.WMI.CMDG directly when it exists.
 *  0x52 returns the BIOS features (bit 0x40000000: white-only keyboard, bit 0x00400000: 3-zone RGB
 *  keyboard, chosen by EC RINF bit 4), 0x7A more features, 0x3D the white keyboard brightness.
 *
 * Only the commands listed in KSET and KGET pass (r1: KSET 0x67 0x27, KGET 0x52 0x7A 0x3D;
 * r2 adds the six fan reads to KGET; r3 adds 0x68 and 0x69 to KSET); everything else returns 0xFFFFFFFE without
 * touching the firmware (so it cannot be mistaken for the firmware's own Ones). The device exists only under macOS (_STA); Windows starts with F7 and never sees
 * this table. No rename patch is needed: nothing in the firmware is replaced.
 *
 * SSDT-CLVK.aml was compiled from this file with iasl (ACPICA, built from github.com/acpica/acpica
 * on 2026-11-30) and disassembled again to check it.
 */
DefinitionBlock ("", "SSDT", 2, "HACK", "CLVK", 0x00000003)
{
    External (_SB_.WMI_.WMBB, MethodObj)    // 3 Arguments
    External (_SB_.WMI_.CMDG, MethodObj)    // 3 Arguments (SSDT-BATT, macOS copy of GCMD)
    External (_SB_.WMI_.GCMD, MethodObj)    // 3 Arguments
    External (_SB_.PCI0.LPCB.EC__.ECOK, IntObj)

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

            // Set command Arg0 with argument Arg1. Returns the firmware's answer (0x67 for 0x67,
            // Ones for 0x27, 0x68 for 0x68, 0x69 for 0x69), 0xFFFFFFFE if the command is not
            // allowed or WMBB is missing.
            Method (KSET, 2, Serialized)
            {
                Local0 = Zero
                If (((Arg0 == 0x67) || (Arg0 == 0x27)))
                {
                    Local0 = One
                }

                If ((Arg0 == 0x69))
                {
                    Local0 = One
                }

                If (((Arg0 == 0x68) && ((Arg1 & 0xFF) >= 0x40)))
                {
                    Local0 = One
                }

                If (Local0)
                {
                    If (CondRefOf (\_SB.WMI.WMBB))
                    {
                        Return (\_SB.WMI.WMBB (Zero, Arg0, Arg1))
                    }
                }

                Return (0xFFFFFFFE)
            }

            // Get command Arg0 with argument Arg1. Returns the value, 0xFFFFFFFE if not allowed.
            // 0x52, 0x7A, 0x3D: features and white keyboard level (r1); 0x63, 0x64, 0x6E, 0x6F,
            // 0x70, 0x71: fan information (r2).
            Method (KGET, 2, Serialized)
            {
                Local0 = Zero
                If ((((Arg0 == 0x52) || (Arg0 == 0x7A)) || (Arg0 == 0x3D)))
                {
                    Local0 = One
                }

                If ((((Arg0 == 0x63) || (Arg0 == 0x64)) || (Arg0 == 0x6E)))
                {
                    Local0 = One
                }

                If ((((Arg0 == 0x6F) || (Arg0 == 0x70)) || (Arg0 == 0x71)))
                {
                    Local0 = One
                }

                If (Local0)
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

                Return (0xFFFFFFFE)
            }

            // EC RAM as mapped by the DSDT (region RAM of \_SB.PCI0.LPCB.EC), read-only use.
            OperationRegion (CLVM, SystemMemory, 0xFF700100, 0x0100)
            Field (CLVM, ByteAcc, Lock, Preserve)
            {
                Offset (0x07),
                M07,    8,      // TMP
                Offset (0x10),
                MADP,   1,      // ADP (AC adapter present)
                Offset (0x92),
                M92,    8,      // CVRT
                M93,    8,      // GTVR
                M94,    8,      // FANT
                M95,    8,      // SKNT
                M96,    8,      // AMBT
                M97,    8,      // MCRT
                Offset (0xC7),
                MC7,    8,      // VGAT
                Offset (0xCE),
                MCE,    8,      // DUT1
                MCF,    8,      // DUT2
                MD0,    8,      // RPM1
                MD1,    8,
                MD2,    8,      // RPM2
                MD3,    8,
                MD4,    8,      // RPM4
                MD5,    8,
                Offset (0xE0),
                ME0,    8,      // RPM3
                ME1,    8
            }

            // r3: 1 on AC, 0 on battery (EC ADP bit). Reads memory only.
            Method (KPWR, 0, NotSerialized)
            {
                Return (MADP)
            }

            // Fan and temperature bytes, see the header. Reads memory only.
            Method (KFAN, 0, Serialized)
            {
                Local0 = Ones
                If (CondRefOf (\_SB.PCI0.LPCB.EC.ECOK))
                {
                    Local0 = \_SB.PCI0.LPCB.EC.ECOK
                }

                // Filled element by element: names inside a Package () would be stored as
                // references, not as the values read now.
                Name (KPKG, Package (0x14) {})
                KPKG [Zero] = Local0
                KPKG [One] = M07
                KPKG [0x02] = MC7
                KPKG [0x03] = M92
                KPKG [0x04] = M93
                KPKG [0x05] = M94
                KPKG [0x06] = M95
                KPKG [0x07] = M96
                KPKG [0x08] = M97
                KPKG [0x09] = MCE
                KPKG [0x0A] = MCF
                KPKG [0x0B] = MD0
                KPKG [0x0C] = MD1
                KPKG [0x0D] = MD2
                KPKG [0x0E] = MD3
                KPKG [0x0F] = MD4
                KPKG [0x10] = MD5
                KPKG [0x11] = ME0
                KPKG [0x12] = ME1
                KPKG [0x13] = 0x02      // layout version of this package
                Return (KPKG)
            }
        }
    }
}
