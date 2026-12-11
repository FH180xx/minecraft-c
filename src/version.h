/*
 * version.h - 全局版本号。
 *
 * 版本只在 V1.0 这一处维护：日志、客户端标识、窗口标题、菜单页脚都引用它，
 * 避免以前 6 个文件各写一份 "0.3.1" 字面量、升级时漏改。
 */
#ifndef MC_VERSION_H
#define MC_VERSION_H

#define MC_VERSION "1.0"

#endif /* MC_VERSION_H */
