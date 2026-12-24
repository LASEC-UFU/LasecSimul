set pagination off
break C:/SourceCode/LasecSimul/engine/cpu/tcg/xtensa_core.c:105
run
signal 0
set $target = core->cpu
printf "INITIAL CPU=%p REF=%u\n", $target, ((Object*)$target)->ref
disable 1
watch ((Object*)$target)->ref
commands 2
silent
printf "REF=%u\n", ((Object*)$target)->ref
bt 7
continue
end
continue
bt
