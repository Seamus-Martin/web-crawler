#ifndef FINDPNG3_H
#define FINDPNG3_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <curl/curl.h>
#include <libxml/HTMLparser.h>
#include <libxml/parser.h>
#include <libxml/xpath.h>
#include <libxml/uri.h>

#define BUF_SIZE ((size_t)1048576)  
#define BUF_INC  ((size_t)524288)  

#define CT_PNG   "image/png"
#define CT_HTML  "text/html"

#define MAX_WAIT_MSECS 1000

#endif