#ifdef _WIN32

#include "win_common.hpp"
#include "win_internal.hpp"

#include <chrono>
#include <vector>

namespace jumpup::platform::detail {

namespace {

InterfaceCounters row_to_counters(const MIB_IF_ROW2& row,
                                    std::string native_id) {
    InterfaceCounters c{};
    c.native_id = std::move(native_id);
    c.ifindex = static_cast<uint32_t>(row.InterfaceIndex);
    c.rx_bytes = row.InOctets;
    c.tx_bytes = row.OutOctets;
    c.rx_packets = row.InUcastPkts + row.InNUcastPkts;
    c.tx_packets = row.OutUcastPkts + row.OutNUcastPkts;
    c.rx_errors = row.InErrors;
    c.tx_errors = row.OutErrors;
    c.rx_dropped = row.InDiscards;
    c.tx_dropped = row.OutDiscards;
    c.timestamp = std::chrono::steady_clock::now();
    return c;
}

class WinBwCounters final : public IBwCounters {
public:
    common::Result<InterfaceCounters> read_counters(
        std::string_view iface_native_id) override {
        const auto luid_res = win::guid_string_to_luid(iface_native_id);
        if (!luid_res) {
            return common::Result<InterfaceCounters>::err(luid_res.error());
        }

        MIB_IF_ROW2 row{};
        row.InterfaceLuid = luid_res.value();
        const NETIO_STATUS st = ::GetIfEntry2(&row);
        if (st != NO_ERROR) {
            return common::Result<InterfaceCounters>::err(
                win::win32_error_to_errno(st), "GetIfEntry2 failed");
        }

        return common::Result<InterfaceCounters>::ok(
            row_to_counters(row, std::string(iface_native_id)));
    }

    common::Result<std::vector<InterfaceCounters>> read_all_counters() override {
        PMIB_IF_TABLE2 table = nullptr;
        const NETIO_STATUS st = ::GetIfTable2(&table);
        if (st != NO_ERROR || table == nullptr) {
            return common::Result<std::vector<InterfaceCounters>>::err(
                win::win32_error_to_errno(st), "GetIfTable2 failed");
        }

        struct TableGuard {
            PMIB_IF_TABLE2 ptr;
            ~TableGuard() {
                if (ptr != nullptr) {
                    ::FreeMibTable(ptr);
                }
            }
        } guard{table};

        std::vector<InterfaceCounters> out;
        out.reserve(table->NumEntries);
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const MIB_IF_ROW2& row = table->Table[i];
            if (row.InterfaceAndOperStatusFlags.FilterInterface) {
                continue;
            }
            const auto guid_res =
                win::luid_to_upper_guid_string(row.InterfaceLuid);
            if (!guid_res) {
                continue;
            }
            out.push_back(row_to_counters(row, guid_res.value()));
        }
        return common::Result<std::vector<InterfaceCounters>>::ok(
            std::move(out));
    }
};

}  // namespace

common::Result<std::unique_ptr<IBwCounters>> create_win_bw_counters() {
    return common::Result<std::unique_ptr<IBwCounters>>::ok(
        std::make_unique<WinBwCounters>());
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
