// Input produced by python -m sim.retention ... --vectors ...
module tb_idle_policy;
    bit clk=0, rst_n=0;
    bit fence, valid, protect;
    bit [47:0] tick;
    bit [15:0] wire_len;
    bit [23:0] prefix;
    bit [1:0] enable, exp_count, exp_action;
    wire [1:0] count, action;
    integer f, rc, rows=0, packets=0, released=0, folded=0;
    hs_idle_policy dut(.fs(1'b0),.*);
    always #5 clk=!clk;
    initial begin
        f=$fopen("decisions.txt","r");
        if (!f) $fatal(1,"missing input");
        repeat (3) @(negedge clk);
        rst_n=1;
        while (!$feof(f)) begin
            rc=$fscanf(f,"%h %h %h %h %h %h %h %h %h\n",fence,valid,protect,tick,
                       wire_len,prefix,enable,exp_count,exp_action);
            if (rc!=9) $fatal(1,"invalid input row %0d",rows+1);
            @(negedge clk);
            rows=rows+1;
            if (count!==exp_count || action!==exp_action)
                $fatal(1,"row %0d got %d/%d expected %d/%d",rows,count,action,exp_count,exp_action);
            packets=packets+valid;
            released=released+count;
            if (released>packets || packets-released>2) $fatal(1,"descriptor balance");
            if (action!=0) folded=folded+count;
        end
        $fclose(f);
        if (!packets || packets!=released) $fatal(1,"pending decisions");
        $display("POLICY PASS rows=%0d packets=%0d folded=%0d",rows,packets,folded);
        $finish;
    end
endmodule
