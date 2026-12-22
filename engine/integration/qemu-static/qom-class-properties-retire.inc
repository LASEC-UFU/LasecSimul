/* Native class-property metadata destruction, after the instance domain.
 * SPDX-License-Identifier: GPL-3.0-or-later */
int lq_tcg_retire_qom_properties(LqTcgQomTypes *output)
{
    if(!output)return -EINVAL;
    int status=lq_qom_types_ready();if(status)return status;
    if(qatomic_load_acquire(&lq_qom_properties_closed)){*output=lq_qom_property_receipt;return 0;}
    if(qatomic_load_acquire(&lq_qom_properties_closing))return -EAGAIN;
    LqTcgQomTypes value={0};status=lq_tcg_inventory_qom_types(&value);if(status)return status;
    if(value.unclassified_payloads)return -EBUSY;
    /* Initial validation above is read-only. Admission closes before any
     * class-table detachment or native ObjectProperty/default destruction. */
    qatomic_store_release(&lq_qom_properties_closing,true);
    for(unsigned i=0;i<lq_qom_type_nodes->len;++i){
        TypeImpl *type=g_ptr_array_index(lq_qom_type_nodes,i);if(!type->class)continue;
        GHashTable *table=type->class->properties;type->class->properties=NULL;g_hash_table_unref(table);
    }
    if(lq_qom_payloads){
        GHashTableIter iter;LqQomClassPayload *record;g_hash_table_iter_init(&iter,lq_qom_payloads);
        while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&record)){g_free(record->allocation);g_free(record);}
        g_hash_table_unref(lq_qom_payloads);lq_qom_payloads=NULL;
    }
    if(lq_qom_borrowed){
        GHashTableIter iter;LqQomBorrowedPayload *record;g_hash_table_iter_init(&iter,lq_qom_borrowed);
        while(g_hash_table_iter_next(&iter,NULL,(gpointer *)&record))g_free(record);
        g_hash_table_unref(lq_qom_borrowed);lq_qom_borrowed=NULL;
    }
    value.properties_closed=true;value.properties_disposed=value.properties;value.payloads_disposed=value.owned_payloads;
    lq_qom_property_receipt=value;qatomic_store_release(&lq_qom_properties_closed,true);*output=value;return 0;
}
