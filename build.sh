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
# 构建 Astra，可选出 .deb 并上传到 apt 仓库。
#
# 做的事：
#   1. 解析参数（并行度 / 是否清理 / 是否出包 / 是否上传）；
#   2. cmake 配置 + 编译（两个 DDS 栈随树构建）；
#   3. 可选 -t/--test：ctest 全量测试（默认不跑；出包/上传前建议跑）；
#   4. 可选 -p：每模块一个 deb + 元包 astra，落在 <build>/distribution/；
#   5. 可选 -u：把 distribution/ 下的 deb 上传到 apt 仓库。
#
# 用法：
#   ./build.sh                  # 配置 + 构建
#   ./build.sh -t               # 构建后跑全量测试
#   ./build.sh -c               # 先删掉构建目录
#   ./build.sh -p               # 出包（默认不跑测试；要跑就加 -t）
#   ./build.sh -t -p --upload   # 测试 + 出包 + 上传
#
# 环境变量：
#   ASTRA_BUILD_DIR             构建目录（默认 build/）
#   ASTRA_INSTALL_PREFIX        安装前缀，仅进 deb 的 payload（默认 /opt/astra）
#   ASTRA_BUILD_TIMESTAMP       deb 文件名里的时间戳（默认 UTC 当前时间）
#   ASTRA_PACKAGE_REPOSITORY    仓库地址；不设则按默认规则拼
#                               http://192.168.9.37:30082/repository/<仓库子路径>/
#   ASTRA_PACKAGE_REPO_USER     仓库用户名（默认 admin）
#   ASTRA_PACKAGE_REPO_PASSWORD 仓库密码（默认 admin）
#   ASTRA_UPLOAD_DRY_RUN=1      只打印上传命令，不真的上传（调试用）
#
# 仓库子路径规则（与 ht-aos-platform 的约定一致）：
#   focal/arm64 -> focal-ports（Ubuntu 20.04 的 arm64 包在 ports 仓库）
#   其余         -> 发行版代号本身（本机 noble）
# ==============================================================================

set -euo pipefail

readonly script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
readonly build_dir="${ASTRA_BUILD_DIR:-${script_dir}/build}"
readonly install_prefix="${ASTRA_INSTALL_PREFIX:-/opt/astra}"
readonly repo_base="${ASTRA_PACKAGE_REPOSITORY:-http://192.168.9.37:30082/repository}"
readonly repo_user="${ASTRA_PACKAGE_REPO_USER:-admin}"
readonly repo_password="${ASTRA_PACKAGE_REPO_PASSWORD:-admin}"
readonly upload_dry_run="${ASTRA_UPLOAD_DRY_RUN:-0}"

jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
clean=0
package=0
upload=0
run_tests=0

if [[ -t 1 ]]; then
    readonly c_step=$'\033[1;34m'
    readonly c_ok=$'\033[1;32m'
    readonly c_err=$'\033[1;31m'
    readonly c_off=$'\033[0m'
else
    readonly c_step="" c_ok="" c_err="" c_off=""
fi

step() { printf '%s==> %s%s\n' "${c_step}" "$*" "${c_off}"; }
ok() { printf '%s    %s%s\n' "${c_ok}" "$*" "${c_off}"; }
sub() { printf '      %s\n' "$*"; }
fail() { printf '%s    %s%s\n' "${c_err}" "$*" "${c_off}" >&2; exit 1; }

usage() {
    sed -n '/^# 构建 Astra/,/^# ====/p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    cat <<'EOF'
选项:
  -j, --jobs N       并行编译任务数（默认：CPU 核数）
  -c, --clean        构建前删除构建目录
  -t, --test         构建后跑全量 ctest（默认不跑）
  -p, --package      出包：每个模块一个 .deb + 元包 astra
  -u, --upload       出包后上传到 apt 仓库（隐含 -p）
  -B, --build-dir D  构建目录（默认 build）
  -h, --help         显示本帮助
EOF
}

# 仓库子路径：Ubuntu 20.04 的 arm64 包归 focal-ports，其余进代号本身的仓库。
repo_slug() {
    local distro="$1"
    local arch="$2"

    case "${distro}:${arch}" in
        focal:arm64) printf '%s\n' "focal-ports" ;;
        *)           printf '%s\n' "${distro}" ;;
    esac
}

detect_codename() {
    local codename=""
    codename="$(. /etc/os-release 2>/dev/null && printf '%s' "${VERSION_CODENAME:-}")"
    if [[ -z "${codename}" ]] && command -v lsb_release >/dev/null 2>&1; then
        codename="$(lsb_release -cs 2>/dev/null || true)"
    fi
    printf '%s\n' "${codename:-unknown}"
}

detect_arch() {
    dpkg --print-architecture 2>/dev/null || echo unknown
}

upload_packages() {
    local distribution="$1"
    local deb_files=()
    local deb_file deb_arch failures=0

    command -v curl >/dev/null 2>&1 || fail "上传需要 curl，请先安装"

    local codename arch slug
    codename="$(detect_codename)"
    arch="$(detect_arch)"
    [[ "${codename}" != "unknown" ]] || fail "无法识别发行版代号，拒绝上传到 .../repository/unknown/"
    slug="$(repo_slug "${codename}" "${arch}")"
    local target="${repo_base%/}/${slug}/"

    mapfile -t deb_files < <(find "${distribution}" -maxdepth 1 -name '*.deb' | sort)
    if [[ ${#deb_files[@]} -eq 0 ]]; then
        fail "没有可上传的包（${distribution}）"
    fi

    step "upload: ${#deb_files[@]} 个包 -> ${target}"
    ok "仓库子路径 ${slug}（${codename}/${arch}）"
    if [[ "${upload_dry_run}" == "1" ]]; then
        ok "ASTRA_UPLOAD_DRY_RUN=1：只打印命令，不上传"
    fi

    for deb_file in "${deb_files[@]}"; do
        deb_arch="${deb_file##*_}"
        deb_arch="${deb_arch%.deb}"
        if [[ "${deb_arch}" != "${arch}" ]]; then
            ok "skip $(basename "${deb_file}")（架构 ${deb_arch} != 本机 ${arch}）"
            continue
        fi
        if [[ "${upload_dry_run}" == "1" ]]; then
            sub "curl -u ${repo_user}:*** -X POST --data-binary @$(basename "${deb_file}") ${target}"
            continue
        fi
        sub "upload $(basename "${deb_file}")"
        if ! curl --fail --show-error --silent \
            -u "${repo_user}:${repo_password}" \
            -X POST \
            -H "Content-Type:multipart/form-data" \
            --data-binary "@${deb_file}" \
            "${target}"; then
            failures=$((failures + 1))
        fi
    done

    if [[ ${failures} -ne 0 ]]; then
        fail "${failures} 个包上传失败"
    fi
    ok "上传完成 ${#deb_files[@]} 个包（仓库 ${slug}）"
}

main() {
    while [[ $# -gt 0 ]]; do
        case "$1" in
            -j|--jobs)      jobs="${2:-}"; shift 2 ;;
            -c|--clean)     clean=1; shift ;;
            -t|--test)      run_tests=1; shift ;;
            -p|--package)   package=1; shift ;;
            -u|--upload)    upload=1; package=1; shift ;;
            -B|--build-dir) build_dir="${2:-}"; shift 2 ;;
            -h|--help)      usage; exit 0 ;;
            *)              fail "unknown option '$1' (try -h)" ;;
        esac
    done

    if ! [[ "${jobs}" =~ ^[1-9][0-9]*$ ]]; then
        fail "-j expects a positive integer, got '${jobs}'"
    fi

    local project_version
    project_version="$(sed -n 's/^project(astra VERSION \([0-9.]*\).*/\1/p' "${script_dir}/CMakeLists.txt" | head -1)"
    [[ -n "${project_version}" ]] || fail "cannot read the project version from CMakeLists.txt"

    step "Astra ${project_version}"
    ok "source:  ${script_dir}"
    ok "build:   ${build_dir}"
    ok "prefix:  ${install_prefix} (only used by the .deb payload; nothing is installed here)"
    ok "jobs:    ${jobs}"

    if [[ ${clean} -eq 1 && -d "${build_dir}" ]]; then
        step "clean: removing ${build_dir}"
        rm -rf "${build_dir}"
    fi

    step "configure"
    cmake -S "${script_dir}" -B "${build_dir}" -G "Unix Makefiles" \
        -DCMAKE_INSTALL_PREFIX="${install_prefix}" \
        -DCMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-RelWithDebInfo}"

    step "build (-${jobs})"
    cmake --build "${build_dir}" --parallel "${jobs}"

    if [[ ${run_tests} -eq 1 ]]; then
        step "test"
        ctest --test-dir "${build_dir}" --output-on-failure
    fi

    local distribution="${build_dir}/distribution"
    if [[ ${package} -eq 1 ]]; then
        step "package"
        rm -rf "${distribution}"
        python3 "${script_dir}/packaging/build_debs.py" \
            --build-dir "${build_dir}" \
            --version "${project_version}" \
            --output-dir "${distribution}" \
            --source-dir "${script_dir}"
        printf '\n'
        ok "packages in ${distribution}:"
        ls -1 "${distribution}"/*.deb | sed 's/^/      /'
    fi

    if [[ ${upload} -eq 1 ]]; then
        [[ ${package} -eq 1 ]] || fail "--upload 需要先出包（加 -p）"
        upload_packages "${distribution}"
    fi

    step "done"
}

if [[ "${BASH_SOURCE[0]}" == "${0}" ]]; then
    main "$@"
fi
