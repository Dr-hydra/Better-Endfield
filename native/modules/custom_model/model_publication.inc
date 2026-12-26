// All receivers of one component (visible renderer, shadow and the paired
// Android UI/World draw) publish together. Preparing a donor does not require
// publishing its replacement: palettes and material slots use the Original.
CommitResult PublishModelBindings(std::vector<PreparedBinding>& transaction,
                                 CompletedResource& primary, CompletedResource* paired=nullptr) {
    if (transaction.empty()) return CommitResult::Restored;
    const auto by_component=[](const auto& a,const auto& b){return a.component_id<b.component_id;};
    std::stable_sort(transaction.begin(),transaction.end(),by_component);
    std::vector<uint32_t> failed;
    failed.reserve(transaction.size());
    const bool force=g_force_apply_runtime.load();
    bool restore_failed=false;
    size_t committed=0;
    for (size_t start=0;start<transaction.size();) {
        const uint32_t id=transaction[start].component_id;
        size_t end=start+1;
        while (end<transaction.size() && transaction[end].component_id==id) ++end;
        const auto group=std::span<PreparedBinding>(transaction).subspan(start,end-start);
        const auto rejected=[&](const CompletedResource& record) {
            return std::find(record.rejected.begin(),record.rejected.end(),id)!=record.rejected.end();
        };
        const auto result=(rejected(primary) || (paired && rejected(*paired))) ? CommitResult::Restored :
            CommitResource<PreparedBinding>(group,ApplyPreparedBinding,RestorePreparedBinding,force);
        if (result==CommitResult::Committed) committed+=group.size();
        else {
            failed.push_back(id);
            restore_failed|=result==CommitResult::RestoreFailed;
        }
        start=end;
    }
    // Mark ownership before any diagnostics or other allocations. A failed
    // restore may have left a new object reachable from a game renderer.
    if (g_construction && (committed || restore_failed)) g_construction->published=true;
    if (!committed) return restore_failed ? CommitResult::RestoreFailed : CommitResult::Restored;
    if (!failed.empty()) {
        primary.partial=true;
        if (paired) paired->partial=true;
        const auto rejected=[&](const auto& binding) {
            return std::binary_search(failed.begin(),failed.end(),binding.component_id);
        };
        std::erase_if(transaction,rejected);
        std::erase_if(primary.bindings,rejected);
        if (paired) std::erase_if(paired->bindings,rejected);
        for (auto id:failed)
            Log("Model component retained after unsuccessful publication C"+std::to_string(id));
        if (restore_failed) Log("Model component restoration incomplete; protecting potentially bound objects");
    }
    return CommitResult::Committed;
}
