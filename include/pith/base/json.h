// 对齐 pi::Json = nlohmann::ordered_json 的语义：
// 保留键的插入顺序，保证读入再写出时与 pi 的输出逐字节一致。
//
// 业务层不要直接依赖 nlohmann 类型名；这里用纯 C 的 pi_json 替代。
// dump_json 沿用 nlohmann 的 replace 语义：非法 UTF-8 字节替换成 U+FFFD，
// 避免严格模式抛 type_error.316 导致 terminate。

#ifndef PITH_BASE_JSON_H
#define PITH_BASE_JSON_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PI_JSON_NULL = 0,
    PI_JSON_BOOL,
    PI_JSON_INT,
    PI_JSON_UINT,
    PI_JSON_FLOAT,
    PI_JSON_STRING,
    PI_JSON_ARRAY,
    PI_JSON_OBJECT
} pi_json_type;

typedef struct pi_json_pair {
    char *key;       // 拥有内存
    size_t key_len;  // 不含 NUL
    struct pi_json *value;
} pi_json_pair;

typedef struct pi_json {
    pi_json_type type;
    union {
        int boolean;
        long long integer;
        unsigned long long uinteger;
        double real;
        struct { char *ptr; size_t len; } string;
        struct { struct pi_json **items; size_t count; size_t cap; } array;
        struct { pi_json_pair *pairs; size_t count; size_t cap; } object;
    } u;
} pi_json;

// 解析 JSON文本。成功返回 AST 根节点；失败返回 NULL。
// error 可选，失败时返回由 malloc 分配的错误字符串，调用方负责 free。
pi_json *pi_json_parse(const char *text, size_t len, char **error);

// 序列化。indent=-1 表示紧凑；indent>=0 表示缩进 N 空格。
// 返回由 malloc 分配的字符串，调用方负责 free。非法 UTF-8 替换成 U+FFFD。
char *pi_json_dump(const pi_json *v, int indent, char **error);

// 构造器。
pi_json *pi_json_new_null(void);
pi_json *pi_json_new_bool(int b);
pi_json *pi_json_new_int(long long i);
pi_json *pi_json_new_uint(unsigned long long u);
pi_json *pi_json_new_float(double f);
pi_json *pi_json_new_string(const char *s, size_t len);  // 复制 s
pi_json *pi_json_new_array(void);
pi_json *pi_json_new_object(void);

// 对象操作：set 成功后拥有 value 的所有权；重复键会替换值并保留键位置。
// get 返回指针但不转移所有权。
int pi_json_object_set(pi_json *o, const char *key, pi_json *value);
pi_json *pi_json_object_get(const pi_json *o, const char *key);

// 数组操作：push 拥有 value 的所有权。
int pi_json_array_push(pi_json *a, pi_json *value);

// 深拷贝。
pi_json *pi_json_copy(const pi_json *v);

// 释放整棵树。
void pi_json_free(pi_json *v);

// 类型查询。
pi_json_type pi_json_get_type(const pi_json *v);

// 便捷取值：从对象里取字符串/整数/布尔。缺失时返回 0。
int pi_json_get_string(const pi_json *obj, const char *key, const char **out, size_t *len);
int pi_json_get_int(const pi_json *obj, const char *key, long long *out);
int pi_json_get_bool(const pi_json *obj, const char *key, int *out);
int pi_json_has(const pi_json *obj, const char *key);

// value("key", default) 语义的等价物：缺失时返回默认值。
const char *pi_json_value_string(const pi_json *obj, const char *key, const char *def);
long long pi_json_value_int(const pi_json *obj, const char *key, long long def);

#ifdef __cplusplus
}
#endif

#endif /* PITH_BASE_JSON_H */