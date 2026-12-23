#!/usr/bin/env python3
"""
gen_keil_project.py -- (re)generate keil/AudioBuddy.uvprojx from the source tree.
gen_keil_project.py —— 根据源码树（重新）生成 keil/AudioBuddy.uvprojx。

Run it after adding or removing a .c file (or edit the project in uVision and
keep both in step -- the generator is only a convenience):
在添加或删除 .c 文件后运行它（或者在 uVision 中编辑工程并保持两者同步 ——
生成器只是为了方便）：

    python tools/keil/gen_keil_project.py

Two targets are produced, one per chip:
    AudioBuddy_PCB   custom board, STM32F429VIT6     BOARD_DISCOVERY=0
    Discovery        STM32F407G-DISC1, STM32F407VGT6 BOARD_DISCOVERY=1
会生成两个目标（target），每种芯片一个：AudioBuddy_PCB 为自制电路板
（STM32F429VIT6，BOARD_DISCOVERY=0）；Discovery 为 STM32F407G-DISC1
（STM32F407VGT6，BOARD_DISCOVERY=1）。

Compiler ARM Compiler 6 (armclang), MicroLIB, -O2, gnu11. Each target has
its own device, memory sizes, flash algorithm and scatter file:
    AudioBuddy_PCB   keil/AudioBuddy_F429.sct  2 MB flash, 192 KB SRAM
    Discovery        keil/AudioBuddy_F407.sct  1 MB flash, 128 KB SRAM
(both: 64 KB CCM for the stack and AB_CCM data). RTE components:
CMSIS:CORE and Device:Startup (startup_stm32f429xx.s or startup_stm32f407xx.s
+ system_stm32f4xx.c from the Keil.STM32F4xx_DFP pack), one copy per target
under keil/RTE/Device/<device>/. Those copies are COMMITTED, already set to
Stack_Size = 0x6000, and listed in the RTE <files> section below (the way
Keil's own pack examples do it), so uVision uses them instead of making
fresh 0x400 copies. See docs/keil_setup.md section 3.
编译器为 ARM Compiler 6（armclang），MicroLIB，-O2，gnu11。每个目标都有自己的
器件、存储器大小、闪存编程算法和分散加载文件：AudioBuddy_PCB 使用
keil/AudioBuddy_F429.sct（2 MB 闪存，192 KB SRAM）；Discovery 使用
keil/AudioBuddy_F407.sct（1 MB 闪存，128 KB SRAM）（两者都有 64 KB CCM，用于栈
和 AB_CCM 数据）。RTE 组件：CMSIS:CORE 和 Device:Startup（来自
Keil.STM32F4xx_DFP pack 的 startup_stm32f429xx.s 或 startup_stm32f407xx.s
+ system_stm32f4xx.c），每个目标一份，位于 keil/RTE/Device/<device>/ 下。这些
副本已提交到仓库，已设置为 Stack_Size = 0x6000，并列在下面的 RTE <files> 段中
（与 Keil 自带 pack 示例的做法相同），因此 uVision 会使用它们，而不是新建默认
0x400 的副本。见 docs/keil_setup.md 第 3 节。

Device strings below are copied from Keil.STM32F4xx_DFP.pdsc in pack 2.17.1
(devices STM32F429VI and STM32F407VG: memory, algorithm and svd entries).
下面的器件字符串复制自 pack 2.17.1 中的 Keil.STM32F4xx_DFP.pdsc（器件
STM32F429VI 和 STM32F407VG 的 memory、algorithm 和 svd 条目）。

Standard library only; no third-party Python packages.
只使用标准库；不依赖第三方 Python 包。
"""
import os
import sys
from xml.sax.saxutils import escape

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
KEIL = os.path.join(ROOT, 'keil')
FW = os.path.join(ROOT, 'firmware', 'stm32')

PACK = 'Keil.STM32F4xx_DFP.2.17.1'


def chip(device, define, flash, sram, algo, svd, sct):
    """One MCU: Keil device variant, CMSIS define, flash and main SRAM size
    (bytes), flash algorithm name (without .FLM), SVD file, scatter file.
    一种 MCU：Keil 器件型号、CMSIS 宏定义、闪存和主 SRAM 大小（字节）、闪存编程
    算法名称（不含 .FLM）、SVD 文件、分散加载文件。"""
    return dict(device=device, define=define, flash=flash, sram=sram, algo=algo, svd=svd, sct=sct)


# STM32F429VIT6: 2 MB flash, SRAM1+2+3 = 112+16+64 KB contiguous at 0x20000000
# (DS9405 figure 19, RM0090 2.3.1). STM32F407VGT6: 1 MB flash, 112+16 KB.
# STM32F429VIT6：2 MB 闪存，SRAM1+2+3 = 112+16+64 KB，从 0x20000000 起连续
# （DS9405 figure 19，RM0090 2.3.1）。STM32F407VGT6：1 MB 闪存，112+16 KB。
F429 = chip('STM32F429VITx', 'STM32F429xx', 0x200000, 0x30000, 'STM32F4xx_2048', 'STM32F429.svd',
            'AudioBuddy_F429.sct')
F407 = chip('STM32F407VGTx', 'STM32F407xx', 0x100000, 0x20000, 'STM32F4xx_1024', 'STM32F407.svd',
            'AudioBuddy_F407.sct')

# RTE config files of component Device:Startup 2.6.3 (pdsc: file attr="config"
# version="2.6.8"). The startup file has a per-chip condition, the system file
# has none. Instances live in keil/RTE/Device/<device>/.
# 组件 Device:Startup 2.6.3 的 RTE 配置文件（pdsc：file attr="config"
# version="2.6.8"）。启动文件带有按芯片区分的条件，system 文件没有。实例位于
# keil/RTE/Device/<device>/ 中。
STARTUP_VERSION = '2.6.8'
TEMPLATES = 'Drivers\\CMSIS\\Device\\ST\\STM32F4xx\\Source\\Templates\\'


# (target name, BOARD_DISCOVERY, chip)
# （目标名称，BOARD_DISCOVERY，芯片）
TARGETS = [('AudioBuddy_PCB', 0, F429), ('Discovery', 1, F407)]


def cpu_str(c):
    return ('IRAM(0x20000000,0x%08X) IRAM2(0x10000000,0x00010000) '
            'IROM(0x08000000,0x%08X) CPUTYPE("Cortex-M4") FPU2 CLOCK(12000000) ELITTLE' % (c['sram'], c['flash']))


def flash_dll(c):
    return ('UL2CM3(-S0 -C0 -P0 -FD20000000 -FC1000 -FN1 -FF0%s '
            '-FS08000000 -FL0%X -FP0($$Device:%s$CMSIS\\Flash\\%s.FLM))'
            % (c['algo'], c['flash'], c['device'], c['algo']))

# Group name -> folder (relative to ROOT); every .c in it is added.
# 组名 -> 文件夹（相对于 ROOT）；其中的每个 .c 文件都会被加入。
GROUPS = [
    ('main', 'firmware/stm32/src'),          # main.c only (non-recursive) / 只有 main.c（不递归）
    ('board', 'firmware/stm32/src/board'),
    ('sys', 'firmware/stm32/src/sys'),
    ('drv', 'firmware/stm32/src/drv'),
    ('bsp', 'firmware/stm32/src/bsp'),
    ('audio', 'firmware/stm32/src/audio'),
    ('practice', 'firmware/stm32/src/practice'),
    ('app', 'firmware/stm32/src/app'),
    ('port', 'firmware/stm32/src/port'),
    ('fatfs', 'firmware/stm32/third_party/fatfs'),
    # STM32Cube HAL v1.8.6, vendored unchanged (STM32CubeF4 v1.29.0 set)
    # STM32Cube HAL v1.8.6，原样随仓库提供（STM32CubeF4 v1.29.0 配套版本）
    ('hal', 'firmware/stm32/third_party/stm32f4xx_hal_driver/Src'),
]
EXCLUDE = {'ffsystem.c',      # only for FF_USE_LFN==3 / FF_FS_REENTRANT (both off) / 仅用于 FF_USE_LFN==3 / FF_FS_REENTRANT（两者都关闭）
           'afile_stdio.c'}   # PC build of the file layer / 文件层的 PC 构建版本

# The vendored CMSIS headers come first: HAL v1.8.6 belongs with CMSIS device
# v2.6.12, while the Keil pack 2.17.1 ships v2.6.8. uVision is expected to
# pass these user include paths before the RTE / pack paths, so that the
# repository's copies (the ones the compile check uses) are found first; not
# yet confirmed in a real uVision build (docs/keil_setup.md, section 2).
# 随仓库提供的 CMSIS 头文件放在最前：HAL v1.8.6 应与 CMSIS device v2.6.12 配套，
# 而 Keil pack 2.17.1 带的是 v2.6.8。预期 uVision 会把这些用户包含路径放在
# RTE / pack 路径之前，从而先找到仓库中的副本（即编译检查所用的头文件）；
# 尚未在真实的 uVision 编译中确认（docs/keil_setup.md 第 2 节）。
INCLUDES = ['firmware/stm32/third_party/cmsis/Core/Include',
            'firmware/stm32/third_party/cmsis/Device/ST/STM32F4xx/Include',
            'firmware/stm32/third_party/stm32f4xx_hal_driver/Inc',
            'firmware/stm32/src/board', 'firmware/stm32/src/sys', 'firmware/stm32/src/drv',
            'firmware/stm32/src/bsp', 'firmware/stm32/src/audio', 'firmware/stm32/src/practice',
            'firmware/stm32/src/app', 'firmware/stm32/src/port', 'firmware/stm32/third_party/fatfs',
            'firmware/stm32/third_party/minimp3', 'shared']
EXTRA_FILES = [('docs', 'README (read me first)', 'docs/keil_setup.md')]


def rel(p):
    """Path relative to keil/, Windows style, as uVision writes it.
    相对于 keil/ 的路径，Windows 风格，与 uVision 写入的格式一致。"""
    return os.path.relpath(os.path.join(ROOT, p), KEIL).replace('/', '\\')


def groups_xml():
    out = []
    for name, folder in GROUPS:
        d = os.path.join(ROOT, folder)
        files = sorted(f for f in os.listdir(d) if f.endswith('.c') and f not in EXCLUDE)
        if not files:
            continue
        out.append('        <Group>\n          <GroupName>%s</GroupName>\n          <Files>' % name)
        for f in files:
            out.append('            <File>\n'
                       '              <FileName>%s</FileName>\n'
                       '              <FileType>1</FileType>\n'
                       '              <FilePath>%s</FilePath>\n'
                       '            </File>' % (f, escape(rel(folder + '/' + f))))
        out.append('          </Files>\n        </Group>')
    for gname, _, path in EXTRA_FILES:
        out.append('        <Group>\n          <GroupName>%s</GroupName>\n          <Files>\n'
                   '            <File>\n              <FileName>%s</FileName>\n'
                   '              <FileType>5</FileType>\n              <FilePath>%s</FilePath>\n'
                   '            </File>\n          </Files>\n        </Group>'
                   % (gname, os.path.basename(path), escape(rel(path))))
    out.append('        <Group>\n          <GroupName>::CMSIS</GroupName>\n        </Group>')
    out.append('        <Group>\n          <GroupName>::Device</GroupName>\n        </Group>')
    return '\n'.join(out)


def target_xml(name, discovery, c):
    defines = '%s USE_HAL_DRIVER HSE_VALUE=8000000 BOARD_DISCOVERY=%d' % (c['define'], discovery)
    DEVICE = c['device']
    inc = ';'.join(rel(p) for p in INCLUDES)
    return f'''    <Target>
      <TargetName>{name}</TargetName>
      <ToolsetNumber>0x4</ToolsetNumber>
      <ToolsetName>ARM-ADS</ToolsetName>
      <uAC6>1</uAC6>
      <TargetOption>
        <TargetCommonOption>
          <Device>{DEVICE}</Device>
          <Vendor>STMicroelectronics</Vendor>
          <PackID>{PACK}</PackID>
          <PackURL>http://www.keil.com/pack/</PackURL>
          <Cpu>{escape(cpu_str(c))}</Cpu>
          <FlashUtilSpec></FlashUtilSpec>
          <StartupFile></StartupFile>
          <FlashDriverDll>{escape(flash_dll(c))}</FlashDriverDll>
          <DeviceId>0</DeviceId>
          <RegisterFile>$$Device:{DEVICE}$Drivers\\CMSIS\\Device\\ST\\STM32F4xx\\Include\\stm32f4xx.h</RegisterFile>
          <SFDFile>$$Device:{DEVICE}$CMSIS\\SVD\\{c['svd']}</SFDFile>
          <OutputDirectory>.\\Objects\\{name}\\</OutputDirectory>
          <OutputName>AudioBuddy</OutputName>
          <CreateExecutable>1</CreateExecutable>
          <CreateLib>0</CreateLib>
          <CreateHexFile>1</CreateHexFile>
          <DebugInformation>1</DebugInformation>
          <BrowseInformation>1</BrowseInformation>
          <ListingPath>.\\Listings\\{name}\\</ListingPath>
          <HexFormatSelection>1</HexFormatSelection>
          <AfterMake>
            <RunUserProg1>1</RunUserProg1>
            <RunUserProg2>0</RunUserProg2>
            <UserProg1Name>fromelf --bin --output .\\Objects\\{name}\\AudioBuddy.bin .\\Objects\\{name}\\AudioBuddy.axf</UserProg1Name>
            <UserProg2Name></UserProg2Name>
          </AfterMake>
        </TargetCommonOption>
        <CommonProperty>
          <UseCPPCompiler>0</UseCPPCompiler>
          <RVCTCodeConst>0</RVCTCodeConst>
          <RVCTZI>0</RVCTZI>
          <RVCTOtherData>0</RVCTOtherData>
          <ModuleSelection>0</ModuleSelection>
          <IncludeInBuild>1</IncludeInBuild>
          <AlwaysBuild>0</AlwaysBuild>
          <GenerateAssemblyFile>0</GenerateAssemblyFile>
          <AssembleAssemblyFile>0</AssembleAssemblyFile>
          <PublicsOnly>0</PublicsOnly>
          <StopOnExitCode>3</StopOnExitCode>
          <CustomArgument></CustomArgument>
          <IncludeLibraryModules></IncludeLibraryModules>
          <ComprImg>1</ComprImg>
        </CommonProperty>
        <DllOption>
          <SimDllName>SARMCM3.DLL</SimDllName>
          <SimDllArguments> -REMAP -MPU</SimDllArguments>
          <SimDlgDll>DCM.DLL</SimDlgDll>
          <SimDlgDllArguments>-pCM4</SimDlgDllArguments>
          <TargetDllName>SARMCM3.DLL</TargetDllName>
          <TargetDllArguments> -MPU</TargetDllArguments>
          <TargetDlgDll>TCM.DLL</TargetDlgDll>
          <TargetDlgDllArguments>-pCM4</TargetDlgDllArguments>
        </DllOption>
        <TargetArmAds>
          <ArmAdsMisc>
            <useUlib>1</useUlib>
            <EndSel>0</EndSel>
            <uLtcg>0</uLtcg>
            <nSecure>0</nSecure>
            <RoSelD>3</RoSelD>
            <RwSelD>3</RwSelD>
            <CodeSel>0</CodeSel>
            <OptFeed>0</OptFeed>
            <NoZi1>0</NoZi1>
            <NoZi2>0</NoZi2>
            <NoZi3>0</NoZi3>
            <NoZi4>0</NoZi4>
            <NoZi5>0</NoZi5>
            <Ro1Chk>0</Ro1Chk>
            <Ro2Chk>0</Ro2Chk>
            <Ro3Chk>0</Ro3Chk>
            <Ir1Chk>1</Ir1Chk>
            <Ir2Chk>0</Ir2Chk>
            <Ra1Chk>0</Ra1Chk>
            <Ra2Chk>0</Ra2Chk>
            <Ra3Chk>0</Ra3Chk>
            <Im1Chk>1</Im1Chk>
            <Im2Chk>1</Im2Chk>
            <OnChipMemories>
              <IRAM>
                <Type>0</Type>
                <StartAddress>0x20000000</StartAddress>
                <Size>0x{c['sram']:X}</Size>
              </IRAM>
              <IROM>
                <Type>1</Type>
                <StartAddress>0x8000000</StartAddress>
                <Size>0x{c['flash']:X}</Size>
              </IROM>
              <IRAM2>
                <Type>0</Type>
                <StartAddress>0x10000000</StartAddress>
                <Size>0x10000</Size>
              </IRAM2>
            </OnChipMemories>
          </ArmAdsMisc>
          <Cads>
            <interw>1</interw>
            <Optim>3</Optim>
            <oTime>0</oTime>
            <SplitLS>0</SplitLS>
            <OneElfS>1</OneElfS>
            <Strict>0</Strict>
            <EnumInt>0</EnumInt>
            <PlainCh>0</PlainCh>
            <Ropi>0</Ropi>
            <Rwpi>0</Rwpi>
            <wLevel>3</wLevel>
            <uThumb>0</uThumb>
            <uSurpInc>0</uSurpInc>
            <uC99>0</uC99>
            <uGnu>0</uGnu>
            <useXO>0</useXO>
            <v6Lang>6</v6Lang>
            <v6LangP>0</v6LangP>
            <vShortEn>0</vShortEn>
            <vShortWch>0</vShortWch>
            <v6Lto>0</v6Lto>
            <v6WtE>0</v6WtE>
            <v6Rtti>0</v6Rtti>
            <VariousControls>
              <MiscControls>-Wno-unused-parameter -Wno-missing-field-initializers</MiscControls>
              <Define>{defines}</Define>
              <Undefine></Undefine>
              <IncludePath>{escape(inc)}</IncludePath>
            </VariousControls>
          </Cads>
          <Aads>
            <interw>1</interw>
            <Ropi>0</Ropi>
            <Rwpi>0</Rwpi>
            <thumb>0</thumb>
            <SplitLS>0</SplitLS>
            <SwStkChk>0</SwStkChk>
            <NoWarn>0</NoWarn>
            <uSurpInc>0</uSurpInc>
            <useXO>0</useXO>
            <ClangAsOpt>4</ClangAsOpt>
            <VariousControls>
              <MiscControls></MiscControls>
              <Define></Define>
              <Undefine></Undefine>
              <IncludePath></IncludePath>
            </VariousControls>
          </Aads>
          <LDads>
            <umfTarg>0</umfTarg>
            <Ropi>0</Ropi>
            <Rwpi>0</Rwpi>
            <noStLib>0</noStLib>
            <RepFail>1</RepFail>
            <useFile>0</useFile>
            <TextAddressRange>0x08000000</TextAddressRange>
            <DataAddressRange>0x20000000</DataAddressRange>
            <pXoBase></pXoBase>
            <ScatterFile>.\\{c['sct']}</ScatterFile>
            <IncludeLibs></IncludeLibs>
            <IncludeLibsPath></IncludeLibsPath>
            <Misc>--map --info sizes --info totals --info unused --info stack --callgraph</Misc>
            <LinkerInputFile></LinkerInputFile>
            <DisabledWarnings></DisabledWarnings>
          </LDads>
        </TargetArmAds>
      </TargetOption>
      <Groups>
{groups_xml()}
      </Groups>
    </Target>'''


def rte_files_xml():
    """The committed RTE config files, one set per target (each target has its
    own device and therefore its own RTE/Device/<device>/ folder).
    已提交到仓库的 RTE 配置文件，每个目标一套（每个目标有自己的器件，因此也有
    自己的 RTE/Device/<device>/ 文件夹）。"""
    out = []
    for tname, _, c in TARGETS:
        startup = 'startup_%s.s' % c['define'].lower()            # startup_stm32f429xx.s
        for name, cond in (('arm\\' + startup, ' condition="%s_ARMCC"' % c['define']),
                           ('system_stm32f4xx.c', '')):
            base = name.split('\\')[-1]
            out.append(f'''      <file attr="config" category="source"{cond} name="{TEMPLATES}{name}" version="{STARTUP_VERSION}">
        <instance index="0">RTE\\Device\\{c['device']}\\{base}</instance>
        <component Cclass="Device" Cgroup="Startup" Cvendor="Keil" Cversion="2.6.3" condition="STM32F4 CMSIS"/>
        <package name="STM32F4xx_DFP" schemaVersion="1.7.2" url="http://www.keil.com/pack/" vendor="Keil" version="2.17.1"/>
        <targetInfos><targetInfo name="{tname}"/></targetInfos>
      </file>''')
    return '\n'.join(out)


def rte_xml():
    infos = ''.join('<targetInfo name="%s"/>' % t for t, _, _ in TARGETS)
    return f'''  <RTE>
    <apis/>
    <components>
      <component Cclass="CMSIS" Cgroup="CORE" Cvendor="ARM" Cversion="5.6.0" condition="ARMv6_7_8-M Device">
        <package name="CMSIS" schemaVersion="1.7.7" url="http://www.keil.com/pack/" vendor="ARM" version="5.9.0"/>
        <targetInfos>{infos}</targetInfos>
      </component>
      <component Cclass="Device" Cgroup="Startup" Cvendor="Keil" Cversion="2.6.3" condition="STM32F4 CMSIS">
        <package name="STM32F4xx_DFP" schemaVersion="1.7.2" url="http://www.keil.com/pack/" vendor="Keil" version="2.17.1"/>
        <targetInfos>{infos}</targetInfos>
      </component>
    </components>
    <files>
{rte_files_xml()}
    </files>
  </RTE>'''


def main():
    xml = ('<?xml version="1.0" encoding="UTF-8" standalone="no" ?>\n'
           '<Project xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
           'xsi:noNamespaceSchemaLocation="project_projx.xsd">\n'
           '  <SchemaVersion>2.1</SchemaVersion>\n'
           '  <Header>### uVision Project, (C) Keil Software -- generated by tools/keil/gen_keil_project.py</Header>\n'
           '  <Targets>\n' + '\n'.join(target_xml(n, d, c) for n, d, c in TARGETS) + '\n  </Targets>\n'
           + rte_xml() + '\n</Project>\n')
    os.makedirs(KEIL, exist_ok=True)
    out = os.path.join(KEIL, 'AudioBuddy.uvprojx')
    with open(out, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(xml)
    n = xml.count('<FileType>1</FileType>') // len(TARGETS)
    print('wrote %s (%d targets, %d C files each)' % (out, len(TARGETS), n))


if __name__ == '__main__':
    sys.exit(main())
