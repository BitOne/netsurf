use Unicode::UCD qw(prop_invmap charprop);
my %n=(L=>0,R=>1,AL=>2,EN=>3,ES=>4,ET=>5,AN=>6,CS=>7,NSM=>8,BN=>9,B=>10,S=>11,WS=>12,ON=>13,LRE=>14,LRO=>15,RLE=>16,RLO=>17,PDF=>18,LRI=>19,RLI=>20,FSI=>21,PDI=>22);
my %long=(Left_To_Right=>'L',Right_To_Left=>'R',Arabic_Letter=>'AL',European_Number=>'EN',European_Separator=>'ES',European_Terminator=>'ET',Arabic_Number=>'AN',Common_Separator=>'CS',Nonspacing_Mark=>'NSM',Boundary_Neutral=>'BN',Paragraph_Separator=>'B',Segment_Separator=>'S',White_Space=>'WS',Other_Neutral=>'ON',Left_To_Right_Embedding=>'LRE',Left_To_Right_Override=>'LRO',Right_To_Left_Embedding=>'RLE',Right_To_Left_Override=>'RLO',Pop_Directional_Format=>'PDF',Left_To_Right_Isolate=>'LRI',Right_To_Left_Isolate=>'RLI',First_Strong_Isolate=>'FSI',Pop_Directional_Isolate=>'PDI');
my ($l,$m)=prop_invmap("Bidi_Class");
my @o; my $last='';
for my $i (0..$#$l){ my $c=$long{$m->[$i]}//$m->[$i]; next if $c eq $last; last if $l->[$i]>0x10ffff; die $c unless exists $n{$c}; push @o,sprintf("{ 0x%x, BIDI_%s }",$l->[$i],$c); $last=$c; }
my ($bl,$bm,$f,$d)=prop_invmap("Bidi_Paired_Bracket_Type");
my @p; for my $i (0..$#$bl){ next unless $bm->[$i] =~ /^O/; my $e=($i<$#$bl?$bl->[$i+1]:0)-1; for my $c ($bl->[$i]..$e){ my $q=charprop($c,"bpb"); push @p,sprintf("{ 0x%x, 0x%x }",$c,ord($q)); } }
sub out { my $s="\t"; my $w=8; for my $x (@_){ my $t="$x, "; if($w+length($t)>80){ $s=~s/ $//; $s.="\n\t"; $w=8;} $s.=$t; $w+=length $t;} $s=~s/, $//; return $s; }
print "static const struct { uint32_t from; uint8_t what; } classes[] = {\n",out(@o),"\n};\n\n/** The brackets that belong together: opening, closing */\nstatic const uint32_t brackets[][2] = {\n",out(@p),"\n};\n";
