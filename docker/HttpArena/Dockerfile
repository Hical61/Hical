# HttpArena — Hical C++20/26 Web Framework
# 多阶段 Docker 构建
#
# 第一阶段：编译 Hical 框架 + HttpArena benchmark 服务器
# 第二阶段：精简运行镜像

# --- 构建阶段 ---
FROM ubuntu:24.04 AS builder

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates gcc-14 g++-14 cmake ninja-build git \
        libboost-all-dev libssl-dev libgtest-dev zlib1g-dev libpq-dev \
    && rm -rf /var/lib/apt/lists/*

# Clone Hical 项目源码（包含 HttpArena benchmark 文件在 docker/HttpArena/ 下）
# HICAL_REF 既能填分支名也能填 commit SHA——提 PR 时 pin 到固定 commit 才能复现跑分，
# 所以这里不用 git clone --branch（那个不认 SHA）
ARG HICAL_REPO=https://github.com/Hical61/Hical.git
ARG HICAL_REF=main

WORKDIR /src
RUN git init . && \
    git remote add origin ${HICAL_REPO} && \
    git fetch --depth 1 origin ${HICAL_REF} && \
    git checkout FETCH_HEAD

# 编译 benchmark 服务器
# - HttpArena 硬件支持 io_uring，因此不设 HICAL_DISABLE_IO_URING
# - -march=native -mtune=native 让编译器做 CPU 级别优化
RUN cmake -B build -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER=gcc-14 \
        -DCMAKE_CXX_COMPILER=g++-14 \
        -DCMAKE_CXX_FLAGS="-march=native -mtune=native" \
        -DHICAL_BUILD_HTTPARENA=ON \
        -DHICAL_WITH_DATABASE=ON \
        -DHICAL_WITH_PGSQL=ON \
        -DHICAL_BUILD_TESTS=OFF \
        -DHICAL_BUILD_EXAMPLES=OFF \
    && cmake --build build --target httparena_server -j$(nproc) \
    && strip build/httparena_server

# --- 运行阶段（最小镜像） ---
FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
        libboost-json1.83.0 libssl3t64 zlib1g libpq5 \
    && rm -rf /var/lib/apt/lists/*

COPY --from=builder /src/build/httparena_server /server

# HttpArena 的 runner 只会给 async-db/fortunes 注入 DATABASE_*，没有给普通档位传
# 自定义环境变量的通道（见 HttpArena scripts/lib/framework.sh 的 docker run 组装）。
# 所以档位参数只能在这里固化：
#   - 连接上限默认 65535，长连接档要攥 100 万条，这里直接给足，其余档位用不到也无害
#   - CON-1M-TLS 需要 TLS 1.3，锁上；其它 TLS 档客户端本来就支持 1.3，不冲突
ENV HICAL_MAX_CONNECTIONS=1200000
ENV HICAL_TLS_MIN_13=1

EXPOSE 8080

CMD ["/server"]
