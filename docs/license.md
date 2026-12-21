# 许可证说明

本插件（`imagegl_plugin`）采用许可证校验：插件内置 4096-bit RSA 公钥（`license/licchk_key.inc`），每次 INVOKE 前验证插件动态库同目录 `imagegl_plugin.lic`（或环境变量 `IMAGEGL_LICENSE_FILE` 指向的文件）的签名与有效期。没有有效许可证时所有操作调用都会被拒绝。

## 如何获得许可证

许可证由维护者统一签发。联系仓库所有者（OpenMediaSource / starsgreen）说明用途与期限，获取一份 `.lic` 文件。

## 安装

把签发的许可证放到插件动态库同目录并命名为 `imagegl_plugin.lic`；或任意位置，通过环境变量指向：

```text
IMAGEGL_LICENSE_FILE=<path>\customer.lic
```

## 许可类型

- `type=perpetual`：永久许可，不带过期日期。
- `type=term`：固定期限许可，正文携带 `expires=YYYY-MM-DD`，到期当天仍有效，次日拒绝。

## 从源码构建

任何人可以从本仓库构建插件，但构建产物**不附带许可证**：签发私钥不随本仓库分发（维护者托管于私有仓库），构建时缺少私钥会跳过签发步骤并在输出中说明原因。想本地无校验调试，可配置 `-DIMAGEGL_LICENSE_ENFORCE=OFF` 编译掉校验（仅限开发用途）。

## 签发与密钥管理（维护者）

签发私钥、签发手册与客户许可证存档托管在私有仓库 `OpenMediaSource/imagegl-license-office`，永不随本仓库或发布包分发。私钥外泄时须重新 `genkey` 并重签所有在用许可证。
