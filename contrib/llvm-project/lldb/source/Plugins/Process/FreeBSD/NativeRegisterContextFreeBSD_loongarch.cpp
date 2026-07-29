//===-- NativeRegisterContextFreeBSD_loongarch.cpp -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#if defined(__loongarch__)

#include "NativeRegisterContextFreeBSD_loongarch.h"

#include "lldb/Utility/DataBufferHeap.h"
#include "lldb/Utility/Endian.h"
#include "lldb/Utility/RegisterValue.h"
#include "lldb/Utility/Status.h"

#include "Plugins/Process/FreeBSD/NativeProcessFreeBSD.h"
#include "Plugins/Process/POSIX/ProcessPOSIXLog.h"
#include "Plugins/Process/Utility/RegisterInfoPOSIX_loongarch64.h"

// clang-format off
#include <sys/param.h>
#include <sys/ptrace.h>
#include <sys/types.h>
// clang-format on

using namespace lldb;
using namespace lldb_private;
using namespace lldb_private::process_freebsd;

// FreeBSD's struct reg/fpreg are kept byte-compatible with LLDB's
// RegisterInfoPOSIX_loongarch64 GPR/FPR layouts (see <machine/reg.h>), so
// register values are copied directly between the ptrace buffers and m_reg_data
// without per-field translation.

NativeRegisterContextFreeBSD *
NativeRegisterContextFreeBSD::CreateHostNativeRegisterContextFreeBSD(
    const ArchSpec &target_arch, NativeThreadFreeBSD &native_thread) {
  return new NativeRegisterContextFreeBSD_loongarch(target_arch, native_thread);
}

NativeRegisterContextFreeBSD_loongarch::NativeRegisterContextFreeBSD_loongarch(
    const ArchSpec &target_arch, NativeThreadFreeBSD &native_thread)
    : NativeRegisterContextRegisterInfo(
          native_thread, new RegisterInfoPOSIX_loongarch64(target_arch, 0)),
      NativeRegisterContextDBReg_loongarch(), m_read_dbreg(false) {
  ::memset(&m_dbreg, 0, sizeof(m_dbreg));
}

RegisterInfoPOSIX_loongarch64 &
NativeRegisterContextFreeBSD_loongarch::GetRegisterInfo() const {
  return static_cast<RegisterInfoPOSIX_loongarch64 &>(
      *m_register_info_interface_up);
}

uint32_t NativeRegisterContextFreeBSD_loongarch::GetRegisterSetCount() const {
  return GetRegisterInfo().GetRegisterSetCount();
}

const RegisterSet *
NativeRegisterContextFreeBSD_loongarch::GetRegisterSet(uint32_t set) const {
  return GetRegisterInfo().GetRegisterSet(set);
}

uint32_t NativeRegisterContextFreeBSD_loongarch::GetUserRegisterCount() const {
  uint32_t count = 0;
  for (uint32_t set = 0; set < GetRegisterSetCount(); ++set)
    count += GetRegisterSet(set)->num_registers;
  return count;
}

Status NativeRegisterContextFreeBSD_loongarch::ReadRegisterSet(uint32_t set) {
  switch (set) {
  case RegisterInfoPOSIX_loongarch64::GPRegSet:
    return NativeProcessFreeBSD::PtraceWrapper(PT_GETREGS, m_thread.GetID(),
                                               m_reg_data.data());
  case RegisterInfoPOSIX_loongarch64::FPRegSet:
    return NativeProcessFreeBSD::PtraceWrapper(
        PT_GETFPREGS, m_thread.GetID(), m_reg_data.data() + sizeof(reg));
  }
  llvm_unreachable("NativeRegisterContextFreeBSD_loongarch::ReadRegisterSet");
}

Status NativeRegisterContextFreeBSD_loongarch::WriteRegisterSet(uint32_t set) {
  switch (set) {
  case RegisterInfoPOSIX_loongarch64::GPRegSet:
    return NativeProcessFreeBSD::PtraceWrapper(PT_SETREGS, m_thread.GetID(),
                                               m_reg_data.data());
  case RegisterInfoPOSIX_loongarch64::FPRegSet:
    return NativeProcessFreeBSD::PtraceWrapper(
        PT_SETFPREGS, m_thread.GetID(), m_reg_data.data() + sizeof(reg));
  }
  llvm_unreachable("NativeRegisterContextFreeBSD_loongarch::WriteRegisterSet");
}

Status NativeRegisterContextFreeBSD_loongarch::ReadRegister(
    const RegisterInfo *reg_info, RegisterValue &reg_value) {
  Status error;

  if (!reg_info)
    return Status::FromErrorString("reg_info NULL");

  const uint32_t reg = reg_info->kinds[lldb::eRegisterKindLLDB];

  if (reg == LLDB_INVALID_REGNUM)
    return Status::FromErrorStringWithFormat(
        "no lldb regnum for %s",
        reg_info && reg_info->name ? reg_info->name : "<unknown register>");

  const uint32_t set = GetRegisterInfo().GetRegisterSetFromRegisterIndex(reg);
  if (set != RegisterInfoPOSIX_loongarch64::GPRegSet &&
      set != RegisterInfoPOSIX_loongarch64::FPRegSet)
    return Status::FromErrorString(
        "LSX/LASX registers are not supported on FreeBSD yet");

  error = ReadRegisterSet(set);
  if (error.Fail())
    return error;

  assert(reg_info->byte_offset + reg_info->byte_size <= m_reg_data.size());
  reg_value.SetBytes(m_reg_data.data() + reg_info->byte_offset,
                     reg_info->byte_size, endian::InlHostByteOrder());
  return error;
}

Status NativeRegisterContextFreeBSD_loongarch::WriteRegister(
    const RegisterInfo *reg_info, const RegisterValue &reg_value) {
  Status error;

  if (!reg_info)
    return Status::FromErrorString("reg_info NULL");

  const uint32_t reg = reg_info->kinds[lldb::eRegisterKindLLDB];

  if (reg == LLDB_INVALID_REGNUM)
    return Status::FromErrorStringWithFormat(
        "no lldb regnum for %s",
        reg_info && reg_info->name ? reg_info->name : "<unknown register>");

  const uint32_t set = GetRegisterInfo().GetRegisterSetFromRegisterIndex(reg);
  if (set != RegisterInfoPOSIX_loongarch64::GPRegSet &&
      set != RegisterInfoPOSIX_loongarch64::FPRegSet)
    return Status::FromErrorString(
        "LSX/LASX registers are not supported on FreeBSD yet");

  error = ReadRegisterSet(set);
  if (error.Fail())
    return error;

  assert(reg_info->byte_offset + reg_info->byte_size <= m_reg_data.size());
  ::memcpy(m_reg_data.data() + reg_info->byte_offset, reg_value.GetBytes(),
           reg_info->byte_size);

  return WriteRegisterSet(set);
}

Status NativeRegisterContextFreeBSD_loongarch::ReadAllRegisterValues(
    lldb::WritableDataBufferSP &data_sp) {
  Status error;

  error = ReadRegisterSet(RegisterInfoPOSIX_loongarch64::GPRegSet);
  if (error.Fail())
    return error;

  error = ReadRegisterSet(RegisterInfoPOSIX_loongarch64::FPRegSet);
  if (error.Fail())
    return error;

  data_sp.reset(new DataBufferHeap(m_reg_data.size(), 0));
  ::memcpy(data_sp->GetBytes(), m_reg_data.data(), m_reg_data.size());

  return error;
}

Status NativeRegisterContextFreeBSD_loongarch::WriteAllRegisterValues(
    const lldb::DataBufferSP &data_sp) {
  Status error;

  if (!data_sp) {
    error = Status::FromErrorStringWithFormat(
        "NativeRegisterContextFreeBSD_loongarch::%s invalid data_sp provided",
        __FUNCTION__);
    return error;
  }

  if (data_sp->GetByteSize() != m_reg_data.size()) {
    error = Status::FromErrorStringWithFormat(
        "NativeRegisterContextFreeBSD_loongarch::%s data_sp contained "
        "mismatched data size, expected %" PRIu64 ", actual %" PRIu64,
        __FUNCTION__, (uint64_t)m_reg_data.size(), (uint64_t)data_sp->GetByteSize());
    return error;
  }

  const uint8_t *src = data_sp->GetBytes();
  if (src == nullptr) {
    error = Status::FromErrorStringWithFormat(
        "NativeRegisterContextFreeBSD_loongarch::%s "
        "DataBuffer::GetBytes() returned a null pointer",
        __FUNCTION__);
    return error;
  }
  ::memcpy(m_reg_data.data(), src, m_reg_data.size());

  error = WriteRegisterSet(RegisterInfoPOSIX_loongarch64::GPRegSet);
  if (error.Fail())
    return error;

  return WriteRegisterSet(RegisterInfoPOSIX_loongarch64::FPRegSet);
}

llvm::Error NativeRegisterContextFreeBSD_loongarch::CopyHardwareWatchpointsFrom(
    NativeRegisterContextFreeBSD &source) {
  auto &r_source =
      static_cast<NativeRegisterContextFreeBSD_loongarch &>(source);
  llvm::Error error = r_source.ReadHardwareDebugInfo();
  if (error)
    return error;

  m_dbreg = r_source.m_dbreg;
  m_hwp_regs = r_source.m_hwp_regs;
  m_max_hwp_supported = r_source.m_max_hwp_supported;
  m_read_dbreg = true;

  // On FreeBSD PT_SETDBREGS writes every watchpoint slot at once.
  return WriteHardwareDebugRegs(eDREGTypeWATCH);
}

llvm::Error NativeRegisterContextFreeBSD_loongarch::ReadHardwareDebugInfo() {
  // Fully stateful: no need to re-read the debug registers once cached.
  if (m_read_dbreg)
    return llvm::Error::success();

  Status res = NativeProcessFreeBSD::PtraceWrapper(PT_GETDBREGS,
                                                   m_thread.GetID(), &m_dbreg);
  if (res.Fail())
    return res.ToError();

  // LoongArch exposes only data watchpoints (DB0..DB7); no code breakpoints.
  m_max_hbp_supported = 0;
  m_max_hwp_supported = m_dbreg.db_nslots;
  assert(m_max_hwp_supported <= m_hwp_regs.size());

  for (uint32_t i = 0; i < m_max_hwp_supported; i++) {
    m_hwp_regs[i].address = m_dbreg.db_slots[i].db_addr;
    m_hwp_regs[i].control = m_dbreg.db_slots[i].db_ctrl;
  }

  m_read_dbreg = true;
  return llvm::Error::success();
}

llvm::Error
NativeRegisterContextFreeBSD_loongarch::WriteHardwareDebugRegs(DREGType) {
  assert(m_read_dbreg && "dbregs must be read before writing them back");

  for (uint32_t i = 0; i < m_max_hwp_supported; i++) {
    m_dbreg.db_slots[i].db_addr = m_hwp_regs[i].address;
    m_dbreg.db_slots[i].db_ctrl = m_hwp_regs[i].control;
  }

  return NativeProcessFreeBSD::PtraceWrapper(PT_SETDBREGS, m_thread.GetID(),
                                             &m_dbreg)
      .ToError();
}

#endif // defined(__loongarch__)
