#include "../components/webui/include/dns_parser.h"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <vector>
#include <cstring>

using namespace buddy;

void test_standard_query() {
    // Basic A record query for captive.apple.com
    std::vector<uint8_t> pkt = {
        0x12, 0x34, // ID
        0x01, 0x00, // Flags: standard query
        0x00, 0x01, // QDCOUNT = 1
        0x00, 0x00, // ANCOUNT = 0
        0x00, 0x00, // NSCOUNT = 0
        0x00, 0x00, // ARCOUNT = 0
        // QNAME: captive.apple.com
        0x07, 'c','a','p','t','i','v','e',
        0x05, 'a','p','p','l','e',
        0x03, 'c','o','m',
        0x00,       // End of QNAME
        0x00, 0x01, // QTYPE = A
        0x00, 0x01  // QCLASS = IN
    };

    uint8_t buf[512];
    std::memcpy(buf, pkt.data(), pkt.size());

    size_t new_len = process_dns_query(buf, pkt.size(), sizeof(buf));

    assert(new_len > pkt.size()); // Appended response
    assert((buf[2] & 0x80) != 0); // QR is set
    assert(buf[3] == 0x00);       // Flags cleared
    assert(buf[7] == 0x01);       // ANCOUNT = 1
    assert(buf[9] == 0x00);       // NSCOUNT = 0
    assert(buf[11] == 0x00);      // ARCOUNT = 0
    
    // Check IP
    assert(buf[new_len - 4] == 192);
    assert(buf[new_len - 3] == 168);
    assert(buf[new_len - 2] == 4);
    assert(buf[new_len - 1] == 1);
}

void test_edns0_query() {
    // Query with OPT record (ARCOUNT = 1)
    std::vector<uint8_t> pkt = {
        0x56, 0x78, // ID
        0x01, 0x20, // Flags (AD bit set maybe)
        0x00, 0x01, // QDCOUNT = 1
        0x00, 0x00, // ANCOUNT = 0
        0x00, 0x00, // NSCOUNT = 0
        0x00, 0x01, // ARCOUNT = 1
        0x04, 't','e','s','t', 0x00, // QNAME
        0x00, 0x01, // QTYPE = A
        0x00, 0x01, // QCLASS = IN
        // OPT RECORD (We don't parse this but it's part of len)
        0x00, 0x00, 0x29, 0x04, 0xd0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };

    uint8_t buf[512];
    std::memcpy(buf, pkt.data(), pkt.size());

    size_t new_len = process_dns_query(buf, pkt.size(), sizeof(buf));

    assert(new_len > 0);
    assert(buf[3] == 0x00); // AD cleared
    assert(buf[11] == 0x00); // ARCOUNT forced to 0
}

void test_malformed_label() {
    // Query with a malformed infinite label (length > 63)
    std::vector<uint8_t> pkt = {
        0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xC0, // Length 192 (> 63)
        0x00
    };
    uint8_t buf[512];
    std::memcpy(buf, pkt.data(), pkt.size());

    size_t new_len = process_dns_query(buf, pkt.size(), sizeof(buf));
    assert(new_len == 0); // Should safely abort
}

// Anyone on the portal's network can send these. Each packet sits in a heap
// buffer of exactly its own size, so ASan sees a read one byte past the end.
void test_hostile_packets() {
    const std::vector<uint8_t> header = {
        0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::vector<std::vector<uint8_t>> tails = {
        {},                          // header only
        {0x80, 0x00},                // reserved label type
        {0xFF, 0x00},                // longest length a byte can hold
        {0x3F, 'a', 'b'},            // label announces 63 bytes, has 2
        {0x02, 'a', 'b'},            // name never ends
        {0x02, 'a', 'b', 0x00},      // no QTYPE or QCLASS
        {0x02, 'a', 'b', 0x00, 0x00, 0x01, 0x00},  // one byte short
    };
    for (const auto& tail : tails) {
        std::vector<uint8_t> pkt = header;
        pkt.insert(pkt.end(), tail.begin(), tail.end());
        pkt.shrink_to_fit();
        // The task's real case, a short packet in a larger buffer. Copied first:
        // the parser marks its input as a response even when it rejects it.
        std::vector<uint8_t> buf(512, 0xFF);
        std::copy(pkt.begin(), pkt.end(), buf.begin());
        assert(process_dns_query(pkt.data(), pkt.size(), pkt.size()) == 0);
        assert(process_dns_query(buf.data(), pkt.size(), buf.size()) == 0);
    }
}

// The same bad length bytes with room to walk: only the 63 limit rejects these.
void test_long_label_inside_the_packet() {
    for (const uint8_t label : {0x40, 0x80, 0xFF}) {
        std::vector<uint8_t> buf(512, 0x00);
        buf[2] = 0x01;
        buf[5] = 0x01;
        buf[12] = label;
        assert(process_dns_query(buf.data(), 400, buf.size()) == 0);
    }
}

// A valid query that fills its buffer leaves no room for the 16-byte answer.
void test_no_room_for_the_answer() {
    std::vector<uint8_t> pkt = {
        0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x02, 'a', 'b', 0x00, 0x00, 0x01, 0x00, 0x01};
    const size_t len = pkt.size();
    for (size_t room = 0; room <= 16; room++) {
        std::vector<uint8_t> buf(len + room);
        std::copy(pkt.begin(), pkt.end(), buf.begin());
        const size_t want = room == 16 ? len + 16 : 0;
        assert(process_dns_query(buf.data(), len, buf.size()) == want);
    }
}

// recvfrom() returned -1 and went straight into the size_t parameter as
// SIZE_MAX, so the label walk was no longer bounded by the buffer and read past
// its end. No zero byte after the header: with one, the walk stops by luck.
void test_failed_recv() {
    std::vector<uint8_t> buf(512, 0x01);
    buf[2] = 0x01;
    assert(process_dns_query(buf.data(), static_cast<size_t>(-1), buf.size()) == 0);
    assert(process_dns_query(buf.data(), buf.size() + 1, buf.size()) == 0);
}

int main() {
    test_standard_query();
    test_edns0_query();
    test_malformed_label();
    test_failed_recv();
    test_hostile_packets();
    test_long_label_inside_the_packet();
    test_no_room_for_the_answer();

    std::cout << "All dns_parser tests passed!" << std::endl;
    return 0;
}
