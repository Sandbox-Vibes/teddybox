#pragma once
typedef struct cJSON cJSON;
cJSON *cJSON_Parse(const char *s);
cJSON *cJSON_GetObjectItem(const cJSON *o, const char *k);
char *cJSON_GetStringValue(const cJSON *o);
void cJSON_Delete(cJSON *o);
