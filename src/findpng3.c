// ECE252 Lab 5 Ethan Hunt, Seamus Martin
#define _XOPEN_SOURCE 700
#include "findpng3.h"

static const unsigned char PNG_SIG[8] = 
    {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

#define max(a, b) \
   ({ __typeof__ (a) _a = (a); \
      __typeof__ (b) _b = (b); \
      _a > _b ? _a : _b; })

typedef struct recv_buf {
    char *buf;
    size_t size;
    size_t max_size;
    char *url;
} RECV_BUF;

typedef struct {
    char **items;
    int capacity;
    int head;
    int tail;
    int num_items;
} url_queue_t;

// Global state
static url_queue_t pending_urls;
static int max_connections = 1;
static int max_pngs = 50;
static char **visited_urls = NULL;
static int num_visited_urls = 0;
static int visited_urls_size = 0;
static char **png_urls = NULL;
static int num_png_urls = 0;
static int png_urls_size = 0;
static FILE *visited_log = NULL;

// Function declarations
static int is_valid_png(const char *buf, size_t size);
static int recv_buf_init(RECV_BUF *ptr, size_t max_size, const char *url);
static void recv_buf_cleanup(RECV_BUF *ptr);
static size_t write_cb_curl(char *p_recv, size_t size, size_t nmemb, void *p_userdata);
static size_t header_cb_curl(char *p_recv, size_t size, size_t nmemb, void *userdata);
static CURL *easy_handle_init(RECV_BUF *ptr, const char *url);
static int process_data(CURL *curl_handle, RECV_BUF *p_recv_buf);
static int process_html(CURL *curl_handle, RECV_BUF *p_recv_buf);
static int process_png(CURL *curl_handle, RECV_BUF *p_recv_buf);
static htmlDocPtr mem_getdoc(char *buf, int size, const char *url);
static xmlXPathObjectPtr getnodeset(htmlDocPtr doc, xmlChar *xpath);
static int find_http(char *buf, int size, const char *base_url);
static void setup_url_queue(url_queue_t *q);
static void expand_queue_size(url_queue_t *q);
static void add_url_to_queue(url_queue_t *q, const char *url);
static char *get_url_from_queue(url_queue_t *q);
static void expand_visited_array(void);
static int already_visited(const char *url);
static void mark_url_visited(const char *url);
static void expand_png_array(void);
static int png_url_already_saved(const char *url);
static void save_png_url(const char *url);
static void add_url_to_frontier(const char *url);
static void write_png_urls_to_file(void);
static void free_all_memory(void);
static char *normalize_url(const char *url);
static int is_lab_png_url(const char *url);

static int is_valid_png(const char *buf, size_t size) {
    if (buf == NULL || size < 8) {
        return 0;
    }
    return memcmp(buf, PNG_SIG, 8) == 0;
}

static char *normalize_url(const char *url) {
    if (url == NULL || url[0] == '\0') {
        return NULL;
    }

    const char *hash = strchr(url, '#');
    size_t len = hash ? (size_t)(hash - url) : strlen(url);

    char *copy = malloc(len + 1);
    if (copy == NULL) {
        exit(1);
    }
    memcpy(copy, url, len);
    copy[len] = '\0';

    char *scheme_end = strstr(copy, "://");
    if (scheme_end != NULL) {
        char *path = strchr(scheme_end + 3, '/');
        if (path != NULL) {
            size_t plen = strlen(path);
            if (plen > 1 && path[plen - 1] == '/') {
                path[plen - 1] = '\0';
            }
        }
    }

    return copy;
}

static int is_lab_png_url(const char *url) {
    if (url == NULL) {
        return 0;
    }

    const char *img_pos = strstr(url, "/img?");
    const char *image_pos = strstr(url, "/image?");
    
    if (img_pos == NULL && image_pos == NULL) {
        return 0;
    }

    const char *check_pos = (img_pos != NULL) ? img_pos : image_pos;
    if (strstr(check_pos, "q=") == NULL) {
        return 0;
    }

    return 1;
}

static void setup_url_queue(url_queue_t *q) {
    q->capacity = 128;
    q->items = malloc(sizeof(char *) * q->capacity);
    if (q->items == NULL) {
        exit(1);
    }
    q->head = 0;
    q->tail = 0;
    q->num_items = 0;
}

static void expand_queue_size(url_queue_t *q) {
    int new_capacity = q->capacity * 2;
    char **new_items = malloc(sizeof(char *) * new_capacity);
    if (new_items == NULL) {
        exit(1);
    }
    for (int i = 0; i < q->num_items; i++) {
        int idx = (q->head + i) % q->capacity;
        new_items[i] = q->items[idx];
    }
    free(q->items);
    q->items = new_items;
    q->capacity = new_capacity;
    q->head = 0;
    q->tail = q->num_items;
}

static void add_url_to_queue(url_queue_t *q, const char *url) {
    if (q->num_items == q->capacity) {
        expand_queue_size(q);
    }
    q->items[q->tail] = strdup(url);
    if (q->items[q->tail] == NULL) {
        exit(1);
    }
    q->tail = (q->tail + 1) % q->capacity;
    q->num_items++;
}

static char *get_url_from_queue(url_queue_t *q) {
    if (q->num_items == 0) {
        return NULL;
    }
    char *url = q->items[q->head];
    q->head = (q->head + 1) % q->capacity;
    q->num_items--;
    return url;
}

static void expand_visited_array(void) {
    if (num_visited_urls == visited_urls_size) {
        int new_size = (visited_urls_size == 0) ? 128 : visited_urls_size * 2;
        char **tmp = realloc(visited_urls, sizeof(char *) * new_size);
        if (tmp == NULL) {
            exit(1);
        }
        visited_urls = tmp;
        visited_urls_size = new_size;
    }
}

static int already_visited(const char *url) {
    for (int i = 0; i < num_visited_urls; i++) {
        if (strcmp(visited_urls[i], url) == 0) {
            return 1;
        }
    }
    return 0;
}

static void mark_url_visited(const char *url) {
    expand_visited_array();
    visited_urls[num_visited_urls] = strdup(url);
    if (visited_urls[num_visited_urls] == NULL) {
        exit(1);
    }
    num_visited_urls++;
}

static void expand_png_array(void) {
    if (num_png_urls == png_urls_size) {
        int new_size = (png_urls_size == 0) ? 128 : png_urls_size * 2;
        char **tmp = realloc(png_urls, sizeof(char *) * new_size);
        if (tmp == NULL) {
            exit(1);
        }
        png_urls = tmp;
        png_urls_size = new_size;
    }
}

static int png_url_already_saved(const char *url) {
    for (int i = 0; i < num_png_urls; i++) {
        if (strcmp(png_urls[i], url) == 0) {
            return 1;
        }
    }
    return 0;
}

static void save_png_url(const char *url) {
    if (num_png_urls >= max_pngs) {
        return;
    }
    if (png_url_already_saved(url)) {
        return;
    }
    expand_png_array();
    png_urls[num_png_urls] = strdup(url);
    if (png_urls[num_png_urls] == NULL) {
        exit(1);
    }
    num_png_urls++;
}

static void add_url_to_frontier(const char *url) {
    if (url == NULL || url[0] == '\0') {
        return;
    }

    char *norm = normalize_url(url);
    if (norm == NULL || norm[0] == '\0') {
        free(norm);
        return;
    }

    if (num_png_urls >= max_pngs) {
        free(norm);
        return;
    }

    if (!already_visited(norm)) {
        mark_url_visited(norm);
        if (num_png_urls < max_pngs) {
            add_url_to_queue(&pending_urls, norm);
        }
    }

    free(norm);
}

static int recv_buf_init(RECV_BUF *ptr, size_t max_size, const char *url) {
    if (ptr == NULL) {
        return 1;
    }
    ptr->buf = malloc(max_size);
    if (ptr->buf == NULL) {
        return 1;
    }
    ptr->size = 0;
    ptr->max_size = max_size;
    ptr->url = url ? strdup(url) : NULL;
    return 0;
}

static void recv_buf_cleanup(RECV_BUF *ptr) {
    if (ptr == NULL) {
        return;
    }
    free(ptr->buf);
    free(ptr->url);
    ptr->buf = NULL;
    ptr->url = NULL;
    ptr->size = 0;
    ptr->max_size = 0;
}

static size_t header_cb_curl(char *p_recv, size_t size, size_t nmemb, void *userdata) {
    (void)p_recv;
    (void)userdata;
    return size * nmemb;
}

static size_t write_cb_curl(char *p_recv, size_t size, size_t nmemb, void *p_userdata) {
    size_t realsize = size * nmemb;
    RECV_BUF *p = (RECV_BUF *)p_userdata;

    if (p->size + realsize + 1 > p->max_size) {
        size_t needed = realsize + 1;
        size_t grow = max(BUF_INC, needed);
        size_t new_size = p->max_size + grow;
        char *q = realloc(p->buf, new_size);
        if (q == NULL) {
            return 0;
        }
        p->buf = q;
        p->max_size = new_size;
    }

    memcpy(p->buf + p->size, p_recv, realsize);
    p->size += realsize;
    p->buf[p->size] = '\0';

    return realsize;
}

static CURL *easy_handle_init(RECV_BUF *ptr, const char *url) {
    if (ptr == NULL || url == NULL) {
        return NULL;
    }
    if (recv_buf_init(ptr, BUF_SIZE, url) != 0) {
        return NULL;
    }

    CURL *curl_handle = curl_easy_init();
    if (curl_handle == NULL) {
        recv_buf_cleanup(ptr);
        return NULL;
    }

    curl_easy_setopt(curl_handle, CURLOPT_URL, url);
    curl_easy_setopt(curl_handle, CURLOPT_WRITEFUNCTION, write_cb_curl);
    curl_easy_setopt(curl_handle, CURLOPT_WRITEDATA, (void *)ptr);
    curl_easy_setopt(curl_handle, CURLOPT_HEADERFUNCTION, header_cb_curl);
    curl_easy_setopt(curl_handle, CURLOPT_HEADERDATA, (void *)ptr);
    curl_easy_setopt(curl_handle, CURLOPT_USERAGENT, "ece252 lab5 crawler");
    curl_easy_setopt(curl_handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl_handle, CURLOPT_UNRESTRICTED_AUTH, 1L);
    curl_easy_setopt(curl_handle, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl_handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl_handle, CURLOPT_COOKIEFILE, "");
    curl_easy_setopt(curl_handle, CURLOPT_PRIVATE, ptr);

    return curl_handle;
}

static htmlDocPtr mem_getdoc(char *buf, int size, const char *url) {
    int opts = HTML_PARSE_NOBLANKS | HTML_PARSE_NOERROR | 
               HTML_PARSE_NOWARNING | HTML_PARSE_NONET;
    htmlDocPtr doc = htmlReadMemory(buf, size, url, NULL, opts);
    return doc;
}

static xmlXPathObjectPtr getnodeset(htmlDocPtr doc, xmlChar *xpath) {
    xmlXPathContextPtr context = xmlXPathNewContext(doc);
    if (context == NULL) {
        return NULL;
    }
    xmlXPathObjectPtr result = xmlXPathEvalExpression(xpath, context);
    xmlXPathFreeContext(context);
    if (result == NULL || xmlXPathNodeSetIsEmpty(result->nodesetval)) {
        xmlXPathFreeObject(result);
        return NULL;
    }
    return result;
}

static int find_http(char *buf, int size, const char *base_url) {
    if (buf == NULL) {
        return 1;
    }

    if (num_png_urls >= max_pngs) {
        return 0;
    }

    htmlDocPtr doc = mem_getdoc(buf, size, base_url);
    if (doc == NULL) {
        return 1;
    }

    xmlChar *xpath = (xmlChar *)"//a/@href";
    xmlXPathObjectPtr links = getnodeset(doc, xpath);
    if (links) {
        xmlNodeSetPtr nodeset = links->nodesetval;
        for (int i = 0; i < nodeset->nodeNr; i++) {
            if (num_png_urls >= max_pngs) {
                break;
            }
            
            xmlChar *href = xmlNodeListGetString(doc, nodeset->nodeTab[i]->xmlChildrenNode, 1);
            if (href != NULL) {
                xmlChar *old = href;
                href = xmlBuildURI(href, (const xmlChar *)base_url);
                xmlFree(old);
                
                if (href != NULL && !strncmp((const char *)href, "http", 4)) {
                    add_url_to_frontier((const char *)href);
                }
                xmlFree(href);
            }
        }
        xmlXPathFreeObject(links);
    }
    xmlFreeDoc(doc);
    return 0;
}

static int process_html(CURL *curl_handle, RECV_BUF *p_recv_buf) {
    char *effective_url = NULL;
    curl_easy_getinfo(curl_handle, CURLINFO_EFFECTIVE_URL, &effective_url);
    if (effective_url == NULL) {
        effective_url = (char *)"";
    }
    find_http(p_recv_buf->buf, (int)p_recv_buf->size, effective_url);
    return 0;
}

static int process_png(CURL *curl_handle, RECV_BUF *p_recv_buf) {
    if (p_recv_buf->buf == NULL || p_recv_buf->size < 8) {
        return 0;
    }
    
    if (!is_valid_png(p_recv_buf->buf, p_recv_buf->size)) {
        return 0;
    }

    char *effective_url = NULL;
    curl_easy_getinfo(curl_handle, CURLINFO_EFFECTIVE_URL, &effective_url);
    if (effective_url == NULL) {
        return 0;
    }

    if (!is_lab_png_url(effective_url)) {
        return 0;
    }

    if (num_png_urls < max_pngs && !png_url_already_saved(effective_url)) {
        save_png_url(effective_url);
    }

    return 0;
}

static int process_data(CURL *curl_handle, RECV_BUF *p_recv_buf) {
    long response_code = 0;
    CURLcode res = curl_easy_getinfo(curl_handle, CURLINFO_RESPONSE_CODE, &response_code);
    if (res != CURLE_OK || response_code >= 400) {
        return 1;
    }

    char *ct = NULL;
    res = curl_easy_getinfo(curl_handle, CURLINFO_CONTENT_TYPE, &ct);
    if (res != CURLE_OK || ct == NULL) {
        return 1;
    }

    if (strstr(ct, CT_HTML) != NULL) {
        return process_html(curl_handle, p_recv_buf);
    } else if (strstr(ct, CT_PNG) != NULL) {
        return process_png(curl_handle, p_recv_buf);
    }

    return 0;
}

static void write_png_urls_to_file(void) {
    FILE *fp = fopen("png_urls.txt", "w");
    if (fp != NULL) {
        for (int i = 0; i < num_png_urls; i++) {
            fprintf(fp, "%s\n", png_urls[i]);
        }
        fclose(fp);
    }
}

static void free_all_memory(void) {
    while (pending_urls.num_items > 0) {
        char *s = get_url_from_queue(&pending_urls);
        free(s);
    }
    free(pending_urls.items);

    for (int i = 0; i < num_visited_urls; i++) {
        free(visited_urls[i]);
    }
    free(visited_urls);

    for (int i = 0; i < num_png_urls; i++) {
        free(png_urls[i]);
    }
    free(png_urls);

    if (visited_log != NULL) {
        fclose(visited_log);
    }
}

int main(int argc, char **argv) {
    char *seed_url = NULL;
    char *log_file_name = NULL;

    for (int i = 1; i < argc; i++) {

        if (strncmp(argv[i], "-t=", 3) == 0) {
            max_connections = atoi(argv[i] + 3);
        } else if (strcmp(argv[i], "-t") == 0) {
            if (i + 1 < argc) {
                max_connections = atoi(argv[++i]);
            }
        }

        else if (strncmp(argv[i], "-m=", 3) == 0) {
            max_pngs = atoi(argv[i] + 3);
        } else if (strcmp(argv[i], "-m") == 0) {
            if (i + 1 < argc) {
                max_pngs = atoi(argv[++i]);
            }
        }

        else if (strncmp(argv[i], "-v=", 3) == 0) {
            log_file_name = argv[i] + 3;
        } else if (strcmp(argv[i], "-v") == 0) {
            if (i + 1 < argc) {
                log_file_name = argv[++i];
            }
        }
        
        else if (argv[i][0] != '-') {
            seed_url = argv[i];
        }
    }

    if (seed_url == NULL) {
        fprintf(stderr, "Usage: %s [-t=NUM] [-m=NUM] [-v=LOGFILE] SEED_URL\n", argv[0]);
        return 1;
    }

    if (max_connections <= 0) max_connections = 1;
    if (max_pngs <= 0) max_pngs = 50;

    if (log_file_name != NULL && log_file_name[0] != '\0') {
        visited_log = fopen(log_file_name, "w");
        if (visited_log == NULL) {
            return 1;
        }
    }

    setup_url_queue(&pending_urls);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    xmlInitParser();

    struct timeval tv;
    gettimeofday(&tv, NULL);
    double start_time = tv.tv_sec + tv.tv_usec / 1000000.0;

    add_url_to_frontier(seed_url);

    CURLM *multi_handle = curl_multi_init();
    int still_running = 0;
    int active_transfers = 0;

    // Main crawling loop
    while (1) {
        if (num_png_urls >= max_pngs) {
            while (pending_urls.num_items > 0) {
                char *url = get_url_from_queue(&pending_urls);
                free(url);
            }
            if (active_transfers == 0) {
                break;
            }
        }
        
        while (active_transfers < max_connections && 
               pending_urls.num_items > 0 && 
               num_png_urls < max_pngs) {
            
            char *url = get_url_from_queue(&pending_urls);
            if (url == NULL) break;

            if (visited_log != NULL) {
                fprintf(visited_log, "%s\n", url);
                fflush(visited_log);
            }

            RECV_BUF *recv_buf = malloc(sizeof(RECV_BUF));
            if (recv_buf == NULL) {
                free(url);
                continue;
            }

            CURL *eh = easy_handle_init(recv_buf, url);
            free(url);

            if (eh != NULL) {
                curl_multi_add_handle(multi_handle, eh);
                active_transfers++;
            } else {
                recv_buf_cleanup(recv_buf);
                free(recv_buf);
            }
        }

        curl_multi_perform(multi_handle, &still_running);

        int msgs_left = 0;
        CURLMsg *msg;
        while ((msg = curl_multi_info_read(multi_handle, &msgs_left))) {
            if (msg->msg == CURLMSG_DONE) {
                CURL *eh = msg->easy_handle;
                RECV_BUF *recv_buf = NULL;
                curl_easy_getinfo(eh, CURLINFO_PRIVATE, &recv_buf);

                if (msg->data.result == CURLE_OK) {
                    process_data(eh, recv_buf);
                }

                curl_multi_remove_handle(multi_handle, eh);
                curl_easy_cleanup(eh);
                recv_buf_cleanup(recv_buf);
                free(recv_buf);
                active_transfers--;
            }
        }

        if (active_transfers == 0 && 
            (pending_urls.num_items == 0 || num_png_urls >= max_pngs)) {
            break;
        }

        if (still_running) {
            int numfds = 0;
            curl_multi_wait(multi_handle, NULL, 0, MAX_WAIT_MSECS, &numfds);
        }
    }

    curl_multi_cleanup(multi_handle);

    gettimeofday(&tv, NULL);
    double end_time = tv.tv_sec + tv.tv_usec / 1000000.0;
    double total_time = end_time - start_time;

    write_png_urls_to_file();
    printf("findpng3 execution time: %f seconds\n", total_time);

    free_all_memory();
    xmlCleanupParser();
    curl_global_cleanup();

    return 0;
}