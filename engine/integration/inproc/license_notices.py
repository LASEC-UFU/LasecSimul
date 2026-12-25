"""Classify explicit notices without resolving licensing compatibility.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re


def referenced_leading_notice(text,identifiers):
    leading=re.match(r'\s*/\*.*?\*/',text,re.S)
    if not leading:return None
    flat=' '.join(re.sub(r'[*/#]',' ',leading[0]).split())
    rest=text[leading.end():]
    extra=bool(re.search(r'\bcopyright\b|SPDX-License-Identifier|\blicen[cs]ed\b|\bGPL\b|'
        r'permission is hereby granted|redistribution and use|public domain',rest,re.I))
    pd=('This file has no copyright assigned and is placed in the Public Domain. '
        'This file is part of the mingw-w64 runtime package. '
        'No warranty is given; refer to the file DISCLAIMER.PD within this package.')
    if flat==pd:
        return dict(license='mixed-public-domain-notices' if extra else 'public-domain-declaration',
            attention='review' if extra else 'none',identifiers=identifiers,
            referencedNotices=['DISCLAIMER.PD'],additionalNoticeDetected=extra)
    gcc_grant=('GCC is free software; you can redistribute it and or modify it under the terms of '
        'the GNU General Public License as published by the Free Software Foundation; either '
        'version 3, or (at your option) any later version.')
    gcc_exception=('Under Section 7 of GPL version 3, you are granted additional permissions described '
        'in the GCC Runtime Library Exception, version 3.1, as published by the Free Software Foundation.')
    if 'GCC Runtime Library Exception' in flat:
        residual=flat.replace(gcc_grant,'').replace(gcc_exception,'')
        another_grant=bool(re.search(r'This (?:code|program|work|library) is (?:free software|licensed)|'
            r'permission is hereby granted|redistribution and use',residual,re.I))
        if gcc_grant in flat and gcc_exception in flat and not extra and not identifiers and not another_grant:
            return dict(license='GPL-3.0-or-later WITH GCC-exception-3.1',attention='review-expression',
                referencedNotices=['COPYING3','COPYING.RUNTIME'])
        return dict(license='unresolved-GCC-runtime-notice',attention='review',identifiers=identifiers)
    return None


def classify(text):
    flat = ' '.join(re.sub(r'[*/#]', ' ', text).split())
    identifiers = sorted(set(s.strip() for s in re.findall(r'SPDX-License-Identifier:\s*([^\r\n*]+)', text)))
    if re.search(r'contributions\s+after\s+2012-01-13', flat, re.I):
        return {'license': 'historical-contributions', 'attention': 'historical-gpl2', 'identifiers': identifiers}
    referenced=referenced_leading_notice(text,identifiers)
    if referenced is not None:return referenced
    if identifiers:
        if len(identifiers) != 1:
            return {'license': 'multiple-SPDX-notices', 'attention': 'review', 'identifiers': identifiers}
        ident = identifiers[0]
        if 'WITH' in ident or re.search(r'\b(?:AND|OR)\b', ident):
            attention = 'review-expression'
        elif ident in ('GPL-2.0', 'GPL-2.0-only', 'GPL-v2-only'):
            attention = 'gpl2-only'
        else:
            attention = 'none'
        return {'license': ident, 'attention': attention, 'identifiers': identifiers}
    # Match the permission statement, not every sentence mentioning GNU or GPL.
    notices = re.findall(r'(?:This (?:work|code|program|library) is (?:free software|licensed)|'
                         r'(?:under|terms of) the GNU (?:Lesser |Library )?General Public License)'
                         r'.*?(?:License\.|license\.|GPL v2\.|GPL,? version [\d.]+\.)', flat, re.I)
    notices = [n for n in notices if re.search(r'general public license|gnu (?:l?gpl)', n, re.I)]
    # The standard grant ends in "later version.", not "License.". Match
    # the complete permission clause, without borrowing later warranty prose.
    notices += re.findall(
        r'This (?:program|library) is free software; you can redistribute it and or '
        r'modify it under the terms of the GNU (?:Lesser |Library )?General Public '
        r'License as published by the Free Software Foundation; either version '
        r'(?:2\.1|2\.0|3\.0|2|3) of the License, or \(at your option\) any later version\.',
        flat, re.I)
    # Short notices ending in "version 2 or later" do not end with "License".
    notices += re.findall(r'(?:This work|This code) is licensed.*?\.', flat, re.I)
    notices = sorted(set(notices))
    if notices:
        permissive = []
        if re.search(r'permission is hereby granted', flat, re.I): permissive.append('MIT-style-notice')
        if re.search(r'redistribution and use in source and binary forms', flat, re.I): permissive.append('BSD-style-notice')
        if permissive:
            return {'license': 'mixed-GNU-permissive-notices', 'attention': 'review',
                    'notices': notices, 'permissiveNotices': permissive}
        results = set()
        for notice in notices:
            lesser = bool(re.search(r'lesser|library general|\blgpl\b', notice, re.I))
            family = 'LGPL' if lesser else 'GPL'
            version = re.search(r'(?:version\s*|\bv)(2\.1|2\.0|3\.0|2|3)\b', notice, re.I)
            if not version:
                results.add('unresolved-GPL-notice'); continue
            number = version[1] if '.' in version[1] else version[1]+'.0'
            if family == 'GPL' and number == '2.1':
                results.add('unresolved-GPL-notice'); continue
            if re.search(r'(?:any\s+)?later', notice, re.I):
                results.add(f'{family}-{number}-or-later')
            elif re.search(r'either version 2.*?version 3', notice, re.I):
                results.add(f'({family}-2.0-only OR {family}-3.0-only)')
            else:
                results.add(f'{family}-{number}-only')
        if len(results) != 1 or 'unresolved-GPL-notice' in results:
            return {'license': 'mixed-or-unresolved-text', 'attention': 'review', 'notices': notices}
        license = results.pop()
        return {'license': license, 'attention': 'gpl2-only' if license == 'GPL-2.0-only' else 'none', 'notices': notices}
    if re.search(r'permission is hereby granted', flat, re.I):
        return {'license': 'MIT-style-notice', 'attention': 'none'}
    if re.search(r'redistribution and use in source and binary forms', flat, re.I):
        return {'license': 'BSD-style-notice', 'attention': 'none'}
    if re.search(r'licen[sc]e|copyright|\bgpl\b|public domain', flat, re.I):
        return {'license': 'unresolved-notice', 'attention': 'review'}
    return {'license': 'no-explicit-notice', 'attention': 'inheritance-review'}
