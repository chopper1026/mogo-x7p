#include "log_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define HEADER "\n# syslog fmt=1 tz=UTC+8 session=22 product=mogo-x7p fw=0.1.1-alpha.2\n"
#define ROW "2026-12-22 19:04:00 +4500ms page=2 from=7\n"
int main(void) {
    assert(log_receipt_code("2345-X7PA") && !log_receipt_code("0ABC-1234"));
    assert(!log_receipt_code("2345-X7P") && !log_receipt_code("2345_X7PA"));
    assert(log_ticket_valid("0123456789abcdef01234567"));
    assert(!log_ticket_valid("0123456789abcdef0123456/"));
    log_parser_t parser={0};
    assert(!log_part_valid(&parser,ROW,sizeof ROW-1));
    assert(!log_part_valid(&parser,HEADER ROW,sizeof(HEADER ROW)-2));
    assert(!parser.header);
    assert(log_part_valid(&parser,HEADER,sizeof HEADER-1));
    assert(parser.header && !parser.event);
    assert(log_part_valid(&parser,ROW,sizeof ROW-1));
    assert(parser.event);
    const char *valid[]={"boot=30 crashes=3 reset=0","page=5 from=7","display_failed full=1 page=2",
        "font_failed page=2","preparing_sleep page=2","resume user=1","shutdown page=2",
        "awake battery=-1 charging=0 page=2","card_ready page=4",
        "wireless page=18 phase=4 rc=-7",
        "sleep elapsed_s=25200 deep_returns=17 timer_wakes=16","sleep before_mv=4130 wake_mv=-1"};
    for (unsigned i=0;i<sizeof valid/sizeof *valid;i++) {
        char line[128];
        int n=snprintf(line,sizeof line,"---- +55ms %s\n",valid[i]);
        assert(log_part_valid(&parser,line,n));
        for (int j=0;j<n;j++) {
            char c=line[j];line[j]=0;
            assert(!log_part_valid(&parser,line,n));
            line[j]=c;
        }
    }
    const char *reject[]={ROW "wifi=secret\n","---- +12ms page=0 from=2 password=x\n",
        "---- +12ms wireless page=19 phase=4 rc=-1 ssid=private\n",
        "---- +12ms sleep before_mv=4130 wake_mv=4041 extra=1\n",
        "---- +12ms book=abcd\n","---- +2ms page=9 from=7\r\n",HEADER "bad\n","---- +1ms page= from=3\n"};
    for (unsigned i=0;i<sizeof reject/sizeof *reject;i++)
        assert(!log_part_valid(&parser,reject[i],strlen(reject[i])));
    puts("PASS X7P diagnostic allowlist, complete lines and receipts");
}
