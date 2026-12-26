// Copyright © 2023-2024 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.
// 从 NootRX 3502570 移植，已适配 NootedRed 的设备上下文与驱动接口。

#pragma once

#include <ASICProfile.hpp>
#include <GPUDriversAMD/PSP.hpp>

namespace Navi
{

    struct Blob
    {
        const UInt8* data;
        UInt32       size;

        template<size_t N>
        constexpr Blob(const UInt8 (&bytes)[N]) :
            data{bytes},
            size{N}
        { }
        constexpr Blob() :
            data{nullptr},
            size{0}
        { }
    };

    static const UInt8 atidmcub_instruction_dcn30[] = {
#embed "../Firmware/Navi/atidmcub_instruction_dcn30.bin"
    };
    static const UInt8 atidmcub_instruction_dcn302[] = {
#embed "../Firmware/Navi/atidmcub_instruction_dcn302.bin"
    };
    static const UInt8 ativvaxy_vcn3[] = {
#embed "../Firmware/Navi/ativvaxy_vcn3.dat"
    };
    static const UInt8 gc_10_3_2_ce_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_ce_ucode.bin"
    };
    static const UInt8 gc_10_3_2_global_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_2_global_tap_delays.bin"
    };
    static const UInt8 gc_10_3_2_me_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_me_ucode.bin"
    };
    static const UInt8 gc_10_3_2_mec_jt_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_mec_jt_ucode.bin"
    };
    static const UInt8 gc_10_3_2_mec_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_mec_ucode.bin"
    };
    static const UInt8 gc_10_3_2_pfp_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_pfp_ucode.bin"
    };
    static const UInt8 gc_10_3_2_rlc_lx6_dram_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlc_lx6_dram_ucode.bin"
    };
    static const UInt8 gc_10_3_2_rlc_lx6_iram_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlc_lx6_iram_ucode.bin"
    };
    static const UInt8 gc_10_3_2_rlc_srlist_cntl[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlc_srlist_cntl.bin"
    };
    static const UInt8 gc_10_3_2_rlc_srlist_gpm_mem[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlc_srlist_gpm_mem.bin"
    };
    static const UInt8 gc_10_3_2_rlc_srlist_srm_mem[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlc_srlist_srm_mem.bin"
    };
    static const UInt8 gc_10_3_2_rlc_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlc_ucode.bin"
    };
    static const UInt8 gc_10_3_2_rlcp_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_2_rlcp_ucode.bin"
    };
    static const UInt8 gc_10_3_2_se0_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_2_se0_tap_delays.bin"
    };
    static const UInt8 gc_10_3_2_se1_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_2_se1_tap_delays.bin"
    };
    static const UInt8 gc_10_3_4_ce_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_ce_ucode.bin"
    };
    static const UInt8 gc_10_3_4_global_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_4_global_tap_delays.bin"
    };
    static const UInt8 gc_10_3_4_me_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_me_ucode.bin"
    };
    static const UInt8 gc_10_3_4_mec_jt_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_mec_jt_ucode.bin"
    };
    static const UInt8 gc_10_3_4_mec_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_mec_ucode.bin"
    };
    static const UInt8 gc_10_3_4_pfp_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_pfp_ucode.bin"
    };
    static const UInt8 gc_10_3_4_rlc_lx6_dram_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlc_lx6_dram_ucode.bin"
    };
    static const UInt8 gc_10_3_4_rlc_lx6_iram_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlc_lx6_iram_ucode.bin"
    };
    static const UInt8 gc_10_3_4_rlc_srlist_cntl[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlc_srlist_cntl.bin"
    };
    static const UInt8 gc_10_3_4_rlc_srlist_gpm_mem[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlc_srlist_gpm_mem.bin"
    };
    static const UInt8 gc_10_3_4_rlc_srlist_srm_mem[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlc_srlist_srm_mem.bin"
    };
    static const UInt8 gc_10_3_4_rlc_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlc_ucode.bin"
    };
    static const UInt8 gc_10_3_4_rlcp_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_4_rlcp_ucode.bin"
    };
    static const UInt8 gc_10_3_4_se0_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_4_se0_tap_delays.bin"
    };
    static const UInt8 gc_10_3_4_se1_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_4_se1_tap_delays.bin"
    };
    static const UInt8 gc_10_3_ce_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_ce_ucode.bin"
    };
    static const UInt8 gc_10_3_global_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_global_tap_delays.bin"
    };
    static const UInt8 gc_10_3_me_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_me_ucode.bin"
    };
    static const UInt8 gc_10_3_mec_jt_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_mec_jt_ucode.bin"
    };
    static const UInt8 gc_10_3_mec_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_mec_ucode.bin"
    };
    static const UInt8 gc_10_3_pfp_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_pfp_ucode.bin"
    };
    static const UInt8 gc_10_3_rlc_lx6_dram_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_rlc_lx6_dram_ucode.bin"
    };
    static const UInt8 gc_10_3_rlc_lx6_iram_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_rlc_lx6_iram_ucode.bin"
    };
    static const UInt8 gc_10_3_rlc_srlist_cntl[] = {
#embed "../Firmware/Navi/gc_10_3_rlc_srlist_cntl.bin"
    };
    static const UInt8 gc_10_3_rlc_srlist_gpm_mem[] = {
#embed "../Firmware/Navi/gc_10_3_rlc_srlist_gpm_mem.bin"
    };
    static const UInt8 gc_10_3_rlc_srlist_srm_mem[] = {
#embed "../Firmware/Navi/gc_10_3_rlc_srlist_srm_mem.bin"
    };
    static const UInt8 gc_10_3_rlc_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_rlc_ucode.bin"
    };
    static const UInt8 gc_10_3_rlcp_ucode[] = {
#embed "../Firmware/Navi/gc_10_3_rlcp_ucode.bin"
    };
    static const UInt8 gc_10_3_se0_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_se0_tap_delays.bin"
    };
    static const UInt8 gc_10_3_se1_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_se1_tap_delays.bin"
    };
    static const UInt8 gc_10_3_se2_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_se2_tap_delays.bin"
    };
    static const UInt8 gc_10_3_se3_tap_delays[] = {
#embed "../Firmware/Navi/gc_10_3_se3_tap_delays.bin"
    };
    static const UInt8 navi21_smc_firmware[] = {
#embed "../Firmware/Navi/navi21_smc_firmware.bin"
    };
    static const UInt8 navi22_smc_firmware[] = {
#embed "../Firmware/Navi/navi22_smc_firmware.bin"
    };
    static const UInt8 navi23_smc_firmware[] = {
#embed "../Firmware/Navi/navi23_smc_firmware.bin"
    };
    static const UInt8 psp_asd[] = {
#embed "../Firmware/Navi/psp_asd.bin"
    };
    static const UInt8 psp_auc[] = {
#embed "../Firmware/psp_auc.bin"
    };
    static const UInt8 psp_dtm[] = {
#embed "../Firmware/psp_dtm.bin"
    };
    static const UInt8 psp_fp[] = {
#embed "../Firmware/psp_fp.bin"
    };
    static const UInt8 psp_hdcp[] = {
#embed "../Firmware/Navi/psp_hdcp.bin"
    };
    static const UInt8 psp_key_database_navi21[] = {
#embed "../Firmware/Navi/psp_key_database_navi21.bin"
    };
    static const UInt8 psp_key_database_navi22[] = {
#embed "../Firmware/Navi/psp_key_database_navi22.bin"
    };
    static const UInt8 psp_key_database_navi23[] = {
#embed "../Firmware/Navi/psp_key_database_navi23.bin"
    };
    static const UInt8 psp_rap[] = {
#embed "../Firmware/Navi/psp_rap.bin"
    };
    static const UInt8 psp_sos_navi21[] = {
#embed "../Firmware/Navi/psp_sos_navi21.bin"
    };
    static const UInt8 psp_sos_navi22[] = {
#embed "../Firmware/Navi/psp_sos_navi22.bin"
    };
    static const UInt8 psp_sos_navi23[] = {
#embed "../Firmware/Navi/psp_sos_navi23.bin"
    };
    static const UInt8 psp_sys_drv_navi21[] = {
#embed "../Firmware/Navi/psp_sys_drv_navi21.bin"
    };
    static const UInt8 psp_sys_drv_navi22[] = {
#embed "../Firmware/Navi/psp_sys_drv_navi22.bin"
    };
    static const UInt8 psp_sys_drv_navi23[] = {
#embed "../Firmware/Navi/psp_sys_drv_navi23.bin"
    };
    static const UInt8 psp_tos_spl_navi21[] = {
#embed "../Firmware/Navi/psp_tos_spl_navi21.bin"
    };
    static const UInt8 psp_tos_spl_navi22[] = {
#embed "../Firmware/Navi/psp_tos_spl_navi22.bin"
    };
    static const UInt8 psp_tos_spl_navi23[] = {
#embed "../Firmware/Navi/psp_tos_spl_navi23.bin"
    };
    static const UInt8 sdma_5_2_2_ucode[] = {
#embed "../Firmware/Navi/sdma_5_2_2_ucode.bin"
    };
    static const UInt8 sdma_5_2_4_ucode[] = {
#embed "../Firmware/Navi/sdma_5_2_4_ucode.bin"
    };
    static const UInt8 sdma_5_2_ucode[] = {
#embed "../Firmware/Navi/sdma_5_2_ucode.bin"
    };

    struct BootFirmware
    {
        Blob keyDatabase, sos, systemDriver, tos;
    };

    using Family = ASICProfile::Family;

    inline BootFirmware bootFirmware(Family family)
    {
        switch (family) {
            case Family::Navi21:
                return {psp_key_database_navi21, psp_sos_navi21, psp_sys_drv_navi21, psp_tos_spl_navi21};
            case Family::Navi22:
                return {psp_key_database_navi22, psp_sos_navi22, psp_sys_drv_navi22, psp_tos_spl_navi22};
            case Family::Navi23:
                return {psp_key_database_navi23, psp_sos_navi23, psp_sys_drv_navi23, psp_tos_spl_navi23};
            default: return {};
        }
    }

    inline Blob ipFirmware(Family family, UInt32 id)
    {
        const bool n21 = family == Family::Navi21;
        const bool n22 = family == Family::Navi22;
        if (!n21 && !n22 && family != Family::Navi23) { return {}; }
        switch (id) {
            case kPSPFirmwareSMU:
                return n21 ? Blob{navi21_smc_firmware} : n22 ? Blob{navi22_smc_firmware} : Blob{navi23_smc_firmware};
            case kPSPFirmwareSDMA0:
                return n21 ? Blob{sdma_5_2_ucode} : n22 ? Blob{sdma_5_2_2_ucode} : Blob{sdma_5_2_4_ucode};
            case kPSPFirmwareVCN0:
            case kPSPFirmwareVCN1: return ativvaxy_vcn3;
            case kPSPFirmwareDMCUB:
                return family == Family::Navi23 ? Blob{atidmcub_instruction_dcn302} : Blob{atidmcub_instruction_dcn30};
            case kPSPFirmwareCE:
                return n21 ? Blob{gc_10_3_ce_ucode} : n22 ? Blob{gc_10_3_2_ce_ucode} : Blob{gc_10_3_4_ce_ucode};
            case kPSPFirmwarePFP:
                return n21 ? Blob{gc_10_3_pfp_ucode} : n22 ? Blob{gc_10_3_2_pfp_ucode} : Blob{gc_10_3_4_pfp_ucode};
            case kPSPFirmwareME:
                return n21 ? Blob{gc_10_3_me_ucode} : n22 ? Blob{gc_10_3_2_me_ucode} : Blob{gc_10_3_4_me_ucode};
            case kPSPFirmwareMEC2:
            case kPSPFirmwareMEC1:
                return n21 ? Blob{gc_10_3_mec_ucode} : n22 ? Blob{gc_10_3_2_mec_ucode} : Blob{gc_10_3_4_mec_ucode};
            case kPSPFirmwareMEC2JT:
            case kPSPFirmwareMEC1JT:
                return n21 ? Blob{gc_10_3_mec_jt_ucode} :
                       n22 ? Blob{gc_10_3_2_mec_jt_ucode} :
                             Blob{gc_10_3_4_mec_jt_ucode};
            case kPSPFirmwareRLC:
                return n21 ? Blob{gc_10_3_rlc_ucode} : n22 ? Blob{gc_10_3_2_rlc_ucode} : Blob{gc_10_3_4_rlc_ucode};
            case kPSPFirmwareRLCP:
                return n21 ? Blob{gc_10_3_rlcp_ucode} : n22 ? Blob{gc_10_3_2_rlcp_ucode} : Blob{gc_10_3_4_rlcp_ucode};
            case kPSPFirmwareRLCSRListGPM:
                return n21 ? Blob{gc_10_3_rlc_srlist_gpm_mem} :
                       n22 ? Blob{gc_10_3_2_rlc_srlist_gpm_mem} :
                             Blob{gc_10_3_4_rlc_srlist_gpm_mem};
            case kPSPFirmwareRLCSRListSRM:
                return n21 ? Blob{gc_10_3_rlc_srlist_srm_mem} :
                       n22 ? Blob{gc_10_3_2_rlc_srlist_srm_mem} :
                             Blob{gc_10_3_4_rlc_srlist_srm_mem};
            case kPSPFirmwareRLCSRListCntl:
                return n21 ? Blob{gc_10_3_rlc_srlist_cntl} :
                       n22 ? Blob{gc_10_3_2_rlc_srlist_cntl} :
                             Blob{gc_10_3_4_rlc_srlist_cntl};
            case kPSPFirmwareRLCLX6IRAM:
                return n21 ? Blob{gc_10_3_rlc_lx6_iram_ucode} :
                       n22 ? Blob{gc_10_3_2_rlc_lx6_iram_ucode} :
                             Blob{gc_10_3_4_rlc_lx6_iram_ucode};
            case kPSPFirmwareRLCLX6DRAM:
                return n21 ? Blob{gc_10_3_rlc_lx6_dram_ucode} :
                       n22 ? Blob{gc_10_3_2_rlc_lx6_dram_ucode} :
                             Blob{gc_10_3_4_rlc_lx6_dram_ucode};
            case kPSPFirmwareGlobalTapDelays:
                return n21 ? Blob{gc_10_3_global_tap_delays} :
                       n22 ? Blob{gc_10_3_2_global_tap_delays} :
                             Blob{gc_10_3_4_global_tap_delays};
            case kPSPFirmwareSE0TapDelays:
                return n21 ? Blob{gc_10_3_se0_tap_delays} :
                       n22 ? Blob{gc_10_3_2_se0_tap_delays} :
                             Blob{gc_10_3_4_se0_tap_delays};
            case kPSPFirmwareSE1TapDelays:
                return n21 ? Blob{gc_10_3_se1_tap_delays} :
                       n22 ? Blob{gc_10_3_2_se1_tap_delays} :
                             Blob{gc_10_3_4_se1_tap_delays};
            case kPSPFirmwareSE2TapDelays: return n21 ? Blob{gc_10_3_se2_tap_delays} : Blob{};
            case kPSPFirmwareSE3TapDelays: return n21 ? Blob{gc_10_3_se3_tap_delays} : Blob{};
            default                      : return {};
        }
    }

    inline Blob applicationFirmware(const UInt8* data, UInt32 length)
    {
        constexpr UInt32 nameOffset = 0x8DB;
        if (!data || length <= nameOffset) { return {}; }
        const auto* name    = reinterpret_cast<const char*>(data + nameOffset);
        const auto  matches = [&](const auto& target)
        { return length - nameOffset >= sizeof(target) && !memcmp(name, target, sizeof(target)); };
        if (matches("AMD DTM Application")) { return psp_dtm; }
        if (matches("AMD RAP Application")) { return psp_rap; }
        if (matches("AMD HDCP Application")) { return psp_hdcp; }
        if (matches("AMD AUC Application")) { return psp_auc; }
        if (matches("AMD FP Application")) { return psp_fp; }
        return {};
    }

}    // namespace Navi
