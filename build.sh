#!/usr/bin/env bash
# ==============================================================================
# Copyright 2026 The Waytous Authors. All Rights Reserved.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# @author  xudaojin
# @email   xudaojin@waytous.com
# @date    2026-11-05
# ==============================================================================
#
# Astra 构建 / 打包脚本（CMake，一个模块一个 deb + 元包）
#
# 与 ht-aos-platform/build.sh 保持同一套用法，只少了「构建 console 镜像」那一步：
# 本树没有容器产物，-p 只出 .deb。
#
# 做的事：
#   1. 解析参数（目标架构 / 时间戳 / 并行度 / 生成器 / 是否清理 / 是否测试）；
#   2. cmake 配置 + 编译（两个 DDS 栈随树构建，无需任何第三方前缀参数）；
#   3. 可选 --test：跑全量 ctest（默认不跑，提交前建议开）；
#   4. 可选 -p/--pack：packaging/build_debs.py 出包（每个模块一个 deb + 元包 astra），
#      产物在 <build>/distribution/，最后打印一张 Module/PackageName/Size 表；
#   5. 可选 -u/--upload：把 distribution/ 下的 deb 上传到 apt 仓库（需要同时 -p）。
#
# 用法：
#   ./build.sh                  # 本机架构只编译，不出 deb
#   ./build.sh --test           # 编译 + 全量 ctest
#   ./build.sh -p               # 编译 + 出包（产物在 build/distribution/）
#   ./build.sh -a arm64 -p      # 交叉编译到 arm64 并出包（需要 ASTRA_TOOLCHAIN_FILE）
#   ./build.sh -a arm64 -j 8    # 指定并行度
#   ./build.sh -c               # 先删掉构建目录再构建
#   ./build.sh -G Ninja         # 改用 Ninja 生成（默认 Unix Makefiles）
#   ./build.sh -p --upload      # 编译 + 出包 + 上传到 apt 仓库
#
# 环境变量：
#   ASTRA_BUILD_DIR             构建目录（默认 build；交叉编译默认 build_<arch>）
#   ASTRA_INSTALL_PREFIX        安装前缀，只进 deb 的 payload（默认 /opt/astra）
#   ASTRA_TOOLCHAIN_FILE        交叉编译用的 CMake toolchain 文件
#   ASTRA_TEST_JOBS             --test 时 ctest 的并行度（默认 1，串行最稳；域会互相踩）
#   ASTRA_PACKAGE_REPOSITORY    apt 仓库地址（默认按发行版代号与架构推导）
#   ASTRA_PACKAGE_REPO_USER     仓库用户名（默认 admin）
#   ASTRA_PACKAGE_REPO_PASSWORD 仓库密码（默认 admin）
#   ASTRA_UPLOAD_DRY_RUN        1 时只打印将要上传什么，不真的上传
#
# 产物命名：astra-<版本>-<时间戳>_<发行版代号>_<架构>.deb
#   模块包：astra-<模块去下划线>-... / 元包：astra-<版本>-...
# ==============================================================================
set -euo pipefail

############################################## 全局变量 ##############################################
SCRIPT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

HOST_ARCH="$(dpkg --print-architecture 2>/dev/null || echo unknown)"
TARGET_ARCH=""
BUILD_TIMESTAMP=""
BUILD_ROOT=""
CROSS_COMPILING="false"
CLEAN="false"
PACK="false"
UPLOAD="false"
RUN_TESTS="false"
OS_DISTRO=""
PACKAGE_REPOSITORY="${ASTRA_PACKAGE_REPOSITORY:-}"
UPLOAD_USER="${ASTRA_PACKAGE_REPO_USER:-admin}"
UPLOAD_PASSWORD="${ASTRA_PACKAGE_REPO_PASSWORD:-admin}"
UPLOAD_DRY_RUN="${ASTRA_UPLOAD_DRY_RUN:-0}"
INSTALL_PREFIX="${ASTRA_INSTALL_PREFIX:-/opt/astra}"
TOOLCHAIN_FILE="${ASTRA_TOOLCHAIN_FILE:-}"
TEST_JOBS="${ASTRA_TEST_JOBS:-1}"

# CMake 生成器：默认 Unix Makefiles（构建机一定有 make）；-G Ninja 需要 ninja-build。
# 同一个构建目录不能来回换生成器 —— CMakeCache.txt 里记着上一次的，换之前要加 -c。
CMAKE_GENERATOR="Unix Makefiles"

JOBS="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"

# 总耗时起点（只打印一行「构建耗时: xx」）
TOTAL_START_MS=0

# 步骤编号：[N/M]（只编译 2 步；--test 加 1 步；出包再加 3 步）
STEP_NO=0
STEP_TOTAL=2
############################################## 全局变量 ##############################################


############################################## 函数 ##############################################
usage() {
    cat <<EOF
用法: $0 [选项]

选项:
  -a, --arch <amd64|arm64>   目标架构（默认：本机架构 ${HOST_ARCH}）
  -t, --timestamp <时间戳>    包版本后缀（默认：UTC 当前时间 %Y%m%d%H%M%S）
  -j, --jobs <N>             并行编译任务数（默认：${JOBS}）
  -G, --generator <生成器>    CMake 生成器：Unix Makefiles | Ninja
  -c, --clean                构建前删除构建目录
      --test                 构建后跑全量 ctest（默认不跑）
  -p, --pack                 打包（每个模块一个 deb + 元包 astra）
  -u, --upload               上传包到 apt 服务器
  -h, --help                 显示本帮助
EOF
}

is_positive_integer() {
    [[ "$1" =~ ^[1-9][0-9]*$ ]]
}

# 归一化架构名：接受 deb 名（amd64/arm64）以及常见别名（x86_64/aarch64）
normalize_arch() {
    case "$1" in
        amd64|x86_64) echo "amd64" ;;
        arm64|aarch64) echo "arm64" ;;
        *) echo "" ;;
    esac
}

# 归一化 CMake 生成器名：接受 CMake 官方写法与常见简写（忽略大小写、多余空白）
normalize_generator() {
    local key
    key="$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]' | tr -s '[:space:]' ' ' \
        | sed -e 's/^ //' -e 's/ $//')"
    case "${key}" in
        "unix makefiles"|"unix makefile"|"makefiles"|"makefile"|"make") echo "Unix Makefiles" ;;
        "ninja"|"ninja build") echo "Ninja" ;;
        *) echo "" ;;
    esac
}

die() {
    echo "错误：$*" >&2
    exit 1
}

# ---------- 耗时统计 ----------
now_ms() {
    local ms
    ms="$(date +%s%3N 2>/dev/null)"
    if [[ "${ms}" =~ ^[0-9]+$ ]]; then
        printf '%s' "${ms}"
    else
        printf '%s' "$(( $(date +%s) * 1000 ))"
    fi
}

format_duration() {
    local ms="$1"
    local total_s=$(( ms / 1000 ))
    if (( total_s < 60 )); then
        printf '%d.%ds' "${total_s}" $(( (ms % 1000) / 100 ))
    else
        printf '%dm%02ds' $(( total_s / 60 )) $(( total_s % 60 ))
    fi
}

print_build_time() {
    local total_ms=$(( $(now_ms) - TOTAL_START_MS ))
    (( total_ms < 0 )) && total_ms=0
    echo "构建耗时: $(format_duration "${total_ms}")"
}

# 发行版代号：交叉编译时读目标 rootfs 的 /etc/os-release，本机编译读宿主机的
detect_os_distro() {
    local root="${1:-}"
    local codename=""
    if [[ -n "${root}" && -r "${root}/etc/os-release" ]]; then
        codename="$(. "${root}/etc/os-release" >/dev/null 2>&1; echo "${VERSION_CODENAME:-${UBUNTU_CODENAME:-}}")"
    fi
    if [[ -z "${codename}" && -r /etc/os-release ]]; then
        codename="$(. /etc/os-release >/dev/null 2>&1; echo "${VERSION_CODENAME:-${UBUNTU_CODENAME:-}}")"
    fi
    if [[ -z "${codename}" ]] && command -v lsb_release >/dev/null 2>&1; then
        codename="$(lsb_release -cs 2>/dev/null || true)"
    fi
    printf '%s\n' "${codename}"
}

# 仓库子路径：Ubuntu 20.04（focal）的 arm64 包归 focal-ports，amd64 仍进 focal；
# 其它发行版两个架构都进代号本身
package_repo_slug() {
    local distro="$1"
    local arch="$2"
    case "${distro}:${arch}" in
        focal:arm64) printf '%s\n' "focal-ports" ;;
        *)           printf '%s\n' "${distro}" ;;
    esac
}

# 步骤编号：总步数在参数解析后确定；upload 跟在产物清单后面，不计入
step() {
    STEP_NO=$(( STEP_NO + 1 ))
    printf '[%d/%d] %s\n' "${STEP_NO}" "${STEP_TOTAL}" "$1"
}
############################################## 函数 ##############################################


############################################## 参数解析 ##############################################
while [[ $# -gt 0 ]]; do
    case "$1" in
        -a|--arch)
            [[ $# -ge 2 ]] || die "$1 需要一个架构参数（amd64 | arm64）"
            TARGET_ARCH="$(normalize_arch "$2")"
            [[ -n "${TARGET_ARCH}" ]] || die "不支持的架构 '$2'（可用：amd64 | arm64）"
            shift 2
            ;;
        -t|--timestamp)
            [[ $# -ge 2 ]] || die "$1 需要一个时间戳参数"
            BUILD_TIMESTAMP="$2"
            shift 2
            ;;
        -j|--jobs)
            [[ $# -ge 2 ]] || die "$1 需要一个并行度参数"
            is_positive_integer "$2" || die "并行度必须为正整数：'$2'"
            JOBS="$2"
            shift 2
            ;;
        -j[0-9]*)
            is_positive_integer "${1#-j}" || die "并行度必须为正整数：'${1#-j}'"
            JOBS="${1#-j}"
            shift
            ;;
        -G|--generator)
            [[ $# -ge 2 ]] || die "$1 需要一个生成器参数（Unix Makefiles | Ninja）"
            CMAKE_GENERATOR="$(normalize_generator "$2")"
            [[ -n "${CMAKE_GENERATOR}" ]] || die "不支持的生成器 '$2'（可用：Unix Makefiles | Ninja）"
            shift 2
            ;;
        --generator=*)
            CMAKE_GENERATOR="$(normalize_generator "${1#--generator=}")"
            [[ -n "${CMAKE_GENERATOR}" ]] || die "不支持的生成器 '${1#--generator=}'（可用：Unix Makefiles | Ninja）"
            shift
            ;;
        -c|--clean)
            CLEAN="true"
            shift
            ;;
        --test)
            RUN_TESTS="true"
            shift
            ;;
        -p|--pack|--package)
            PACK="true"
            shift
            ;;
        -u|--upload)
            UPLOAD="true"
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "未知参数：$1" >&2
            usage >&2
            exit 1
            ;;
    esac
done
############################################## 参数解析 ##############################################


############################################## 目标架构解析 ##############################################
if [[ -z "${TARGET_ARCH}" ]]; then
    TARGET_ARCH="${HOST_ARCH}"
elif [[ "${TARGET_ARCH}" == "${HOST_ARCH}" ]]; then
    echo "提示：--arch ${TARGET_ARCH} 与本机架构相同，按本机编译处理" >&2
else
    CROSS_COMPILING="true"
fi

if [[ "${CROSS_COMPILING}" == "true" ]]; then
    [[ -n "${TOOLCHAIN_FILE}" ]] \
        || die "交叉编译到 ${TARGET_ARCH} 需要 toolchain 文件：用 ASTRA_TOOLCHAIN_FILE=<path-to-toolchain.cmake> 指定
# 当前树只带 vendored DDS 的源码，没有交叉工具链；去掉 -a 即按本机架构构建。"
    [[ -f "${TOOLCHAIN_FILE}" ]] || die "toolchain 文件不存在：${TOOLCHAIN_FILE}"
    BUILD_ROOT="${ASTRA_BUILD_DIR:-${SCRIPT_ROOT}/build_${TARGET_ARCH}}"
else
    BUILD_ROOT="${ASTRA_BUILD_DIR:-${SCRIPT_ROOT}/build}"
fi

STEP_TOTAL=2
if [[ "${RUN_TESTS}" == "true" ]]; then
    STEP_TOTAL=$(( STEP_TOTAL + 1 ))
fi
if [[ "${PACK}" == "true" ]]; then
    STEP_TOTAL=$(( STEP_TOTAL + 3 ))
fi

if [[ "${UPLOAD}" == "true" && "${PACK}" != "true" ]]; then
    die "上传需要先出包：请加 -p/--pack（例如 -p --upload）"
fi

if [[ "${CROSS_COMPILING}" == "true" ]]; then
    OS_DISTRO="$(detect_os_distro "")"
else
    OS_DISTRO="$(detect_os_distro "")"
fi
[[ -n "${OS_DISTRO}" ]] || OS_DISTRO="unknown"
PACKAGE_REPO_SLUG="$(package_repo_slug "${OS_DISTRO}" "${TARGET_ARCH}")"
PACKAGE_REPO_CUSTOM="false"
if [[ -n "${PACKAGE_REPOSITORY}" ]]; then
    PACKAGE_REPO_CUSTOM="true"
else
    PACKAGE_REPOSITORY="http://192.168.9.37:30082/repository/${PACKAGE_REPO_SLUG}/"
fi
############################################## 目标架构解析 ##############################################


############################################## 版本号 ##############################################
PROJECT_VERSION="$(sed -n 's/^project(astra VERSION \([0-9][0-9.]*\).*/\1/p' "${SCRIPT_ROOT}/CMakeLists.txt" | head -n1)"
[[ -n "${PROJECT_VERSION}" ]] || die "无法从 CMakeLists.txt 解析 project VERSION"

BUILD_TIMESTAMP="${BUILD_TIMESTAMP:-$(date -u +%Y%m%d%H%M%S)}"
[[ "${BUILD_TIMESTAMP}" =~ ^[0-9][0-9A-Za-z.+~]*$ ]] \
    || die "时间戳非法：'${BUILD_TIMESTAMP}'（要求以数字开头，只能包含数字、字母、. + ~）"

VERSION="${PROJECT_VERSION}-${BUILD_TIMESTAMP}"
############################################## 版本号 ##############################################


############################################## 清理 ##############################################
if [[ "${CLEAN}" == "true" ]]; then
    case "${BUILD_ROOT}" in
        "${SCRIPT_ROOT}"/build*) ;;
        *) die "拒绝清理非预期目录：${BUILD_ROOT}" ;;
    esac
    echo "清理构建目录：${BUILD_ROOT}"
    rm -rf -- "${BUILD_ROOT}"
fi
############################################## 清理 ##############################################


############################################## 生成器校验 ##############################################
case "${CMAKE_GENERATOR}" in
    Ninja)
        command -v ninja >/dev/null 2>&1 \
            || die "生成器 Ninja 未安装（apt-get install -y ninja-build，或改用 -G \"Unix Makefiles\"）"
        ;;
    "Unix Makefiles")
        command -v make >/dev/null 2>&1 \
            || die "生成器 Unix Makefiles 需要 make（apt-get install -y build-essential，或改用 -G Ninja）"
        ;;
esac

CACHED_GENERATOR=""
if [[ -f "${BUILD_ROOT}/CMakeCache.txt" ]]; then
    CACHED_GENERATOR="$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "${BUILD_ROOT}/CMakeCache.txt" | head -n1)"
fi
if [[ -n "${CACHED_GENERATOR}" && "${CACHED_GENERATOR}" != "${CMAKE_GENERATOR}" ]]; then
    die "构建目录 ${BUILD_ROOT} 由 '${CACHED_GENERATOR}' 生成，本次要求 '${CMAKE_GENERATOR}'。
CMake 不允许同一个构建目录换生成器，二选一：
  - 沿用原来的生成器：$0 -G \"${CACHED_GENERATOR}\"
  - 重建构建目录    ：$0 -c -G \"${CMAKE_GENERATOR}\"（会删掉 ${BUILD_ROOT}）"
fi
############################################## 生成器校验 ##############################################


############################################## 构建信息 ##############################################
TOTAL_START_MS="$(now_ms)"

echo "============================================================"
echo " Astra 构建"
echo "   版本      : ${VERSION}"
echo "   目标架构  : ${TARGET_ARCH}（宿主 ${HOST_ARCH}）$([[ "${CROSS_COMPILING}" == "true" ]] && echo "，交叉编译")"
echo "   目标发行版: ${OS_DISTRO}"
if [[ "${CROSS_COMPILING}" == "true" ]]; then
    echo "   工具链    : ${TOOLCHAIN_FILE}"
fi
echo "   生成器    : ${CMAKE_GENERATOR}"
echo "   构建目录  : ${BUILD_ROOT}"
echo "   并行度    : ${JOBS}"
echo "   安装前缀  : ${INSTALL_PREFIX}（只进 deb 的 payload）"
echo "   测试      : $([[ "${RUN_TESTS}" == "true" ]] && echo "开（ctest -j ${TEST_JOBS}）" || echo "关（加 --test 打开）")"
echo "============================================================"
############################################## 构建信息 ##############################################


############################################## cmake 配置 ##############################################
CMAKE_ARGS=(
    -S "${SCRIPT_ROOT}"
    -B "${BUILD_ROOT}"
    -G "${CMAKE_GENERATOR}"
    -DCMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-RelWithDebInfo}"
    -DCMAKE_INSTALL_PREFIX="${INSTALL_PREFIX}"
)
if [[ "${CROSS_COMPILING}" == "true" ]]; then
    CMAKE_ARGS+=(-DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}")
fi

step "cmake 配置"
cmake "${CMAKE_ARGS[@]}"
############################################## cmake 配置 ##############################################


############################################## 编译 ##############################################
step "编译（-j ${JOBS}）"
cmake --build "${BUILD_ROOT}" --parallel "${JOBS}"
############################################## 编译 ##############################################


if [[ "${RUN_TESTS}" == "true" ]]; then
############################################## 测试 ##############################################
step "测试（ctest -j ${TEST_JOBS}）"
# 并行度默认 1：测试用例共用一批 DDS 域，两棵树/两批用例同时跑会互相看见对方的发布者
ctest --test-dir "${BUILD_ROOT}" --output-on-failure --parallel "${TEST_JOBS}"
############################################## 测试 ##############################################
fi


if [[ "${PACK}" == "true" ]]; then
############################################## 出包 ##############################################
step "清理上次产物"
DISTRIBUTION_DIR="${BUILD_ROOT}/distribution"
if [[ -d "${DISTRIBUTION_DIR}" ]]; then
    rm -rf -- "${DISTRIBUTION_DIR}" 2>/dev/null || \
        die "无法删除 ${DISTRIBUTION_DIR}（确认权限后重试：sudo rm -rf '${DISTRIBUTION_DIR}'）"
fi

step "生成 deb（每模块一个 + 元包）"
python3 "${SCRIPT_ROOT}/packaging/build_debs.py" \
    --build-dir "${BUILD_ROOT}" \
    --version "${PROJECT_VERSION}" \
    --timestamp "${BUILD_TIMESTAMP}" \
    --codename "${OS_DISTRO}"

step "产物清单"
shopt -s nullglob
debs=("${DISTRIBUTION_DIR}"/*.deb)
shopt -u nullglob
[[ ${#debs[@]} -gt 0 ]] || die "没有产出任何 deb（${DISTRIBUTION_DIR}）"

MODULE_WIDTH=6
PKG_WIDTH=11
ROWS_MODULE=()
ROWS_PACKAGE=()
ROWS_SIZE=()
ROWS_PAIR=()

add_row() {
    ROWS_MODULE+=("$1")
    ROWS_PACKAGE+=("$2")
    ROWS_SIZE+=("$3")
    (( ${#1} > MODULE_WIDTH )) && MODULE_WIDTH=${#1}
    (( ${#2} > PKG_WIDTH )) && PKG_WIDTH=${#2}
    return 0
}

# 模块包在前、元包在后：元包的 Package 就是 astra，其余 astra-<module>
for deb in "${debs[@]}"; do
    package="$(dpkg-deb -f "${deb}" Package 2>/dev/null || echo "?")"
    arch="$(dpkg-deb -f "${deb}" Architecture 2>/dev/null || echo "?")"
    version="$(dpkg-deb -f "${deb}" Version 2>/dev/null || echo "?")"
    [[ "${arch}" == "${TARGET_ARCH}" ]] \
        || die "$(basename "${deb}") 的架构是 ${arch}，与目标 ${TARGET_ARCH} 不一致"
    [[ "${version}" == "${VERSION}" ]] \
        || die "$(basename "${deb}") 的版本是 ${version}，与预期 ${VERSION} 不一致"
    module="bundle"
    if [[ "${package}" != "astra" ]]; then
        module="${package#astra-}"
    fi
    ROWS_PAIR+=("${module}|$(basename "${deb}")|$(du -h "${deb}" | cut -f1)")
done

# 组件包在前、元包最后（与 ht-aos-platform 的表一致）
for entry in "${ROWS_PAIR[@]}"; do
    [[ "${entry#bundle|}" == "${entry}" ]] && add_row "$(echo "${entry}" | cut -d'|' -f1)" "$(echo "${entry}" | cut -d'|' -f2)" "$(echo "${entry}" | cut -d'|' -f3)"
done
for entry in "${ROWS_PAIR[@]}"; do
    [[ "${entry#bundle|}" != "${entry}" ]] && add_row "bundle" "$(echo "${entry}" | cut -d'|' -f2)" "$(echo "${entry}" | cut -d'|' -f3)"
done

echo
printf " %-${MODULE_WIDTH}s  %-${PKG_WIDTH}s  %8s\n" "Module" "PackageName" "Size"
printf " %s  %s  %s\n" \
    "$(printf '%*s' "${MODULE_WIDTH}" '' | tr ' ' '-')" \
    "$(printf '%*s' "${PKG_WIDTH}" '' | tr ' ' '-')" \
    "$(printf '%*s' 8 '' | tr ' ' '-')"
for index in "${!ROWS_MODULE[@]}"; do
    printf " %-${MODULE_WIDTH}s  %-${PKG_WIDTH}s  %8s\n" \
        "${ROWS_MODULE[$index]}" "${ROWS_PACKAGE[$index]}" "${ROWS_SIZE[$index]}"
done
echo
echo "共 ${#debs[@]} 个 deb，在 ${DISTRIBUTION_DIR}"
############################################## 出包 ##############################################
fi


############################################## 上传 ##############################################
if [[ "${UPLOAD}" == "true" ]]; then
    echo
    echo "============================================================"
    echo " 上传 deb 到 apt 仓库"
    echo "   仓库       : ${PACKAGE_REPOSITORY}"
    echo "   目标发行版 : ${OS_DISTRO} / ${TARGET_ARCH}"
    if [[ "${PACKAGE_REPO_CUSTOM}" == "true" ]]; then
        echo "   （仓库地址由 ASTRA_PACKAGE_REPOSITORY 指定；按规则应为 ${PACKAGE_REPO_SLUG}）"
    fi
    echo "============================================================"

    command -v curl >/dev/null 2>&1 || die "上传需要 curl，请先安装"
    [[ "${OS_DISTRO}" != "unknown" ]] || die "无法识别目标发行版代号，拒绝上传到 .../repository/unknown/"

    shopt -s nullglob
    upload_debs=("${BUILD_ROOT}/distribution"/*.deb)
    shopt -u nullglob
    [[ ${#upload_debs[@]} -gt 0 ]] || die "没有找到可上传的包（${BUILD_ROOT}/distribution）"

    for deb in "${upload_debs[@]}"; do
        echo "upload $(basename "${deb}")"
        if [[ "${UPLOAD_DRY_RUN}" == "1" ]]; then
            continue
        fi
        if ! curl --fail --show-error --silent \
            -u "${UPLOAD_USER}:${UPLOAD_PASSWORD}" \
            -X POST \
            -H "Content-Type:multipart/form-data" \
            --data-binary "@${deb}" \
            "${PACKAGE_REPOSITORY}"; then
            die "上传失败：$(basename "${deb}")"
        fi
    done

    if [[ "${UPLOAD_DRY_RUN}" == "1" ]]; then
        echo "dry run：共 ${#upload_debs[@]} 个包，未真的上传"
    else
        echo "上传完成：${#upload_debs[@]} 个包"
    fi
fi
############################################## 上传 ##############################################


############################################## 耗时汇总 ##############################################
print_build_time
############################################## 耗时汇总 ##############################################
